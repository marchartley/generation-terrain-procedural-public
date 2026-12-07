#include "EnvPoint.h"
#include "EnvObject/EnvironmentalScene.h"

#include "serialization/Serializer.h"

EnvPoint::EnvPoint()
    : EnvObject()
{
}

EnvPoint *EnvPoint::clone() const
{
    return new EnvPoint(*this);
}

EnvObjectInstance* EnvPoint::instantiate()
{
    auto newObject = new EnvPointInstance(this);
    return newObject;
}

void EnvPoint::clearKelvinlets()
{
    for (auto& k : mainKelvinlets) {
        delete k;
    }
    mainKelvinlets.clear();
}

EnvPointInstance::EnvPointInstance()
    : EnvPointInstance(nullptr)
{

}
EnvPointInstance::EnvPointInstance(EnvPoint *definition)
    : EnvObjectInstance(definition)
{

}

float EnvPointInstance::getSqrDistance(const Vector3 &position)
{
    return (position - this->position).norm2();
}

std::map<std::string, Vector3> EnvPointInstance::getAllProperties(const Vector3 &position) const
{
    Vector3 diff = (this->position - position);
    return {
        {"default", this->position},
        {"center", this->position},
        {"start", this->position},
        {"end", this->position},
        {"inside", (diff.norm2() < this->getDefinition()->radius * this->getDefinition()->radius ? Vector3(true) : Vector3(false))},
        {"normal", diff.normalized()},
        {"dir", Vector3::invalid},
        {"curvature", Vector3(this->getDefinition()->radius, 0, 0)}
    };
}

EnvPointInstance *EnvPointInstance::clone()
{
    EnvPointInstance* self = new EnvPointInstance(*this);
    self->_patch = nullptr;
    self->geometryNeedsUpdate = true;
    return self;
}

bool EnvPointInstance::placeInTerrain(const Vector3 &seedPosition)
{
    if (!seedPosition.isValid() || !scene->canPlacePoint(*getDefinition(), seedPosition, this)) { // Not sure if second test is really needed...
        // std::cout << "WTF pos = " << seedPosition << std::endl;
        return false;
    }
    this->position = seedPosition;
    // this->translate(seedPosition.xy());
    this->recomputeEvaluationPoints();
    this->fitnessScoreAtCreation = this->evaluate();
    if (this->fitnessScoreAtCreation < this->getDefinition()->minScore) {
        // std::cout << "Evaluation of " << name << " for " << this->position << " : " << fitnessScoreAtCreation << " / " << this->minScore << std::endl;
        return false;
    }
    this->spawnTime = this->scene->currentTime;
    return true;
}

bool EnvPointInstance::placeInTerrain(const Curve& seedCurve)
{
    if (seedCurve.empty())
        return false;
    return this->placeInTerrain(seedCurve.back());
}

void EnvPointInstance::improvePositionning(float maxDistance)
{
    if (!getDefinition()->optimizePosition || createdManually || !std::isfinite(maxDistance) || maxDistance <= 0) return;
    // Placement/survival and relaxation need not optimize the same field.
    // In particular, established colonies should follow habitat changes rather
    // than their own larval source/sink footprint.
    auto objective = [this](const Vector3& p) {
        return evaluateFitting(p);
    };
    Vector3 best = position;
    float bestScore = objective(position);
    if (!std::isfinite(bestScore) || !scene) return;
    // Search both sides: a forward difference can point away from a nearby
    // maximum. Smaller trials avoid overshooting a shallow moving optimum.
    for (int trial = 0; trial < 4; ++trial) {
        const float distance = std::ldexp(maxDistance, -trial);
        for (int x = -1; x <= 1; ++x) for (int y = -1; y <= 1; ++y) {
            if (x == 0 && y == 0) continue;
            const Vector3 candidate = position + Vector3(float(x), float(y)).normalized() * distance;
            if (!candidate.isValid() || candidate.x() < 0 || candidate.y() < 0 ||
                candidate.x() > scene->flowfield.sizeX - 1 || candidate.y() > scene->flowfield.sizeY - 1 ||
                !scene->canPlacePoint(*getDefinition(), candidate, this)) continue;
            const float score = objective(candidate);
            if (std::isfinite(score) && score > bestScore + 1e-6f * std::max(1.f, std::abs(bestScore))) { bestScore = score; best = candidate; }
        }
    }
    if (best != position) translate(best - position);
}

void EnvPointInstance::recomputeEvaluationPoints()
{
    this->evaluationPositions = {position};
}

void EnvPointInstance::applyDeposition(EnvMaterial& material) {
    const auto& rates=getDefinition()->materialDepositionRate;
    const auto found=rates.find(material.name);
    if(found==rates.end())return;
    const auto& exchange=found->second;
    applyMaterialExchange(material,exchange.radius,exchange.rate*computeGrowingState(),exchange.kernel);
}

void EnvPointInstance::applyAbsorption(EnvMaterial& material) {
    const auto& rates=getDefinition()->materialAbsorptionRate;
    const auto found=rates.find(material.name);
    if(found==rates.end())return;
    const auto& exchange=found->second;
    applyMaterialExchange(material,exchange.radius,-exchange.rate*computeGrowingState(),exchange.kernel);
}

void EnvPointInstance::applyDepositionOnDeath() {
    const float maturity=computeGrowingState();
    for(const auto& [name,exchange]:getDefinition()->materialDepositionOnDeath) {
        if(exchange.radius==0 || exchange.rate==0 || maturity==0)continue;
        applyMaterialExchange(scene->materials.at(name),exchange.radius,exchange.rate*maturity,exchange.kernel);
    }
}

GridV3& EnvPointInstance::computeFlowModification(GridV3& waterFlow, float scale)
{
    std::vector<RelativeKelvinlet> relativeFlows;
    for (size_t i = 0; i < this->getDefinition()->mainKelvinlets.size(); i++) {
        if (this->getDefinition()->mainKelvinlets[i]->valid()) {
            relativeFlows.push_back(RelativeKelvinlet(this->getDefinition()->mainKelvinlets[i], this->position, scale));
        }
    }

    if (relativeFlows.empty()) return waterFlow;
    const Vector3 initialFlow = waterFlow.interpolate(this->position);
    float flowAngle = initialFlow.getSignedAngleWith(Vector3(1, 0, 0));
    float flowStrength = initialFlow.length();
    waterFlow.iterateParallel([&](const Vector3& p) {
        for (const auto& relativeK : relativeFlows) {
            waterFlow[p] += relativeK.evaluate(p, flowAngle, flowStrength, true);
        }
    });
    return waterFlow;
}

ImplicitPatch* EnvPointInstance::createImplicitPatch(const GridF &heights, ImplicitPrimitive *previousPrimitive)
{
    if (!geometryNeedsUpdate) return this->_patch;
    if (this->getDefinition()->implicitShape == ImplicitPatch::PredefinedShapes::None) {
        previousPrimitive = nullptr;
        return nullptr;
    }
    const float growingState = computeGrowingState();
    if (growingState <= 0.f) return createEmptyGrowthPatch(previousPrimitive);
    const auto* definition = getDefinition();
    const Vector3 dimensions(definition->radius * growingState, definition->radius * growingState,
                             definition->radius * growingState * definition->height);
    Vector3 patchPosition = position.xy() - dimensions.xy() * .5f;
    patchPosition.z() = heights(position.xy());
    const float sigma = definition->radius * .25f * growingState;
    ImplicitPrimitive* patch = previousPrimitive;
    if (!patch) patch = ImplicitPatch::createPredefinedShape(definition->implicitShape, dimensions, sigma, {}, false);
    else {
        patch->predefinedShape = definition->implicitShape;
        patch->dimensions = dimensions;
        patch->parametersProvided = {sigma};
        patch->optionalCurve = {};
        patch->update();
    }

    patch->position = patchPosition;
    patch->supportDimensions = dimensions;
    patch->material = this->getDefinition()->material;
    patch->name = this->getDefinition()->name;
    for (ImplicitPatch* node = patch; node; node = node->parent) node->_cached = false;
    this->_patch = patch;
    this->_cachedHeightfield.clear();
    this->geometryNeedsUpdate = false;
    return patch;
}

EnvPointInstance &EnvPointInstance::translate(const Vector3 &translation)
{
    this->position.translate(translation);
    // this->evaluationPosition.translate(translation);
    for (auto& p : evaluationPositions)
        p.translate(translation);
    this->_cachedFlowModif.clear();
    this->_cachedHeightfield.clear();
    this->geometryNeedsUpdate = true;
    return *this;
}
