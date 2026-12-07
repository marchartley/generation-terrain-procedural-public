#include "EnvCurve.h"
#include <limits>
#include "EnvObject/EnvironmentalScene.h"

#include "serialization/Serializer.h"

EnvCurve::EnvCurve()
    : EnvObject()
{}

EnvObjectInstance* EnvCurve::instantiate()
{
    auto newObject = new EnvCurveInstance(this);
    return newObject;
}

EnvCurve *EnvCurve::clone() const
{
    return new EnvCurve(*this);
}

void EnvCurve::clearKelvinlets()
{
    for (auto& k : startingPointKelvinlets) {
        delete k;
    }
    for (auto& k : endingPointKelvinlets) {
        delete k;
    }
    for (auto& k : curveKelvinlets) {
        delete k;
    }
    startingPointKelvinlets.clear();
    endingPointKelvinlets.clear();
    curveKelvinlets.clear();
}

EnvCurveInstance::EnvCurveInstance()
    : EnvCurveInstance(nullptr)
{

}
EnvCurveInstance::EnvCurveInstance(EnvCurve* definition)
    : EnvObjectInstance(definition)
{

}

float EnvCurveInstance::getSqrDistance(const Vector3 &position)
{
    return (position - this->curve.estimateClosestPos(position)).norm2();
}

std::map<std::string, Vector3> EnvCurveInstance::getAllProperties(const Vector3 &position) const
{
    float closestTime = this->curve.estimateClosestTime(position);
    Vector3 closestPos = this->curve.getPoint(closestTime);
    float curvature = 0;
    if (curve.size() >= 3) {
        int i = int(std::round(closestTime * curve.numSegments()));
        if (curve.isClosed() || (i > 0 && i < int(curve.size())-1)) {
            auto left = curve.get(i) - curve.get(i-1), right = curve.get(i+1) - curve.get(i);
            const float h = (left.norm() + right.norm()) * .5f;
            if (h > 1e-6f) curvature = std::atan2(left.cross(right).norm(), left.dot(right)) / h;
        }
    }
    return {
        {"default", closestPos},
        {"center", this->curve.center()},
        {"start", this->curve.front()},
        {"end", this->curve.back()},
        {"inside", ((position - closestPos).norm2() < this->getDefinition()->width * this->getDefinition()->width ? Vector3(true) : Vector3(false))},
        {"normal", this->curve.getNormal(closestTime)},
        {"dir", this->curve.getDirection(closestTime)},
        {"curvature", Vector3(curvature, 0, 0)}
    };
}

EnvCurveInstance *EnvCurveInstance::clone()
{
    EnvCurveInstance* self = new EnvCurveInstance(*this);
    self->snake.params = &self->relaxationParameters;
    self->snake.field = &self->fittingField;
    self->_patch = nullptr;
    self->geometryNeedsUpdate = true;
    if (snake.contour) self->snake.contour.reset(snake.contour->clone());
    return self;
}

void EnvCurveInstance::prepareSnake(float smoothingScale)
{
    const auto* definition = getDefinition();
    relaxationParameters = *definition->snakeParameters;
    if (relaxationParameters.targetLength <= 0) relaxationParameters.targetLength = definition->length;
    if (fittedTargetLength > 0) relaxationParameters.targetLength = std::min(relaxationParameters.targetLength, fittedTargetLength);
    GridF image(scene->flowfield.getDimensions());
    image.iterate([&](const Vector3i& p) { const float value = evaluateFitting(p); image(p) = std::isfinite(value) ? value : 0.f; });
    if (relaxationParameters.smoothingRadius > 0) image = image.gaussianSmooth(relaxationParameters.smoothingRadius * smoothingScale, true);
    fittingField = SnakeImageFieldExplicit(image);
    snake.params = &relaxationParameters;
    snake.field = &fittingField;
    snake.stepSize = std::min(.5f, relaxationParameters.sampleSpacing * .5f);
}

bool EnvCurveInstance::placeInTerrain(const Vector3& seed)
{
    if (!scene || !seed.isValid()) return false;
    fittedTargetLength = 0;
    prepareSnake(2.f);
    const auto* definition = getDefinition();
    Polyline initial;
    if (definition->curveFollow == EnvCurve::SKELETON) {
        initial = ContinuousCurveOptimizer::traceRidge(seed, fittingField, definition->length,
            relaxationParameters.sampleSpacing, std::max(.0001f, definition->minScore * .25f), relaxationParameters.collapseFirstAndLastPoint);
    } else if (definition->curveFollow == EnvCurve::ISOVALUE) {
        initial = ContinuousCurveOptimizer::followIsolevel(seed, [&](const Vector3& p) { return fittingField.getImage(p); }, definition->length);
    } else {
        Vector3 direction = fittingField.getGradient(seed).normalized();
        if (direction.norm2() < 1e-6f) direction = Vector3(1,0);
        initial = Polyline({seed-direction*definition->length*.5f, seed+direction*definition->length*.5f});
    }
    if (initial.size() < 2 || initial.length() < std::max(.001f, definition->minimumLength)) return false;
    // A soft requested length must not stretch a supported short ridge across an empty gap.
    fittedTargetLength = initial.length();
    relaxationParameters.targetLength = std::min(relaxationParameters.targetLength, fittedTargetLength);
    snake.position = initial.center();
    std::shared_ptr<Curve> fitted = std::make_shared<Polyline>(initial);
    // Capture at a broad scale, then refine on the configured narrow field.
    // Each stage has its own objective; raw fitness alone decides acceptance.
    if (relaxationParameters.smoothingRadius > 0) {
        fitted = snake.runSegmentation(fitted, 25);
        prepareSnake(1.5f);
        fitted = snake.runSegmentation(fitted, 25);
    }
    prepareSnake();
    fitted = snake.runSegmentation(fitted, 100);
    return placeInTerrain(*fitted);
}

bool EnvCurveInstance::placeInTerrain(const Curve& input)
{
    const auto* definition = getDefinition();
    if (input.size() < 2) return false;
    auto sampled = SnakeSegmentation::discretize(input, definition->snakeParameters->sampleSpacing);
    curve = *sampled; curve.setClosed(input.isClosed());
    if (curve.length() < std::max(.001f, definition->minimumLength) || !curve.checkAutointersections().empty()) return false;
    recomputeEvaluationPoints();
    for (const auto& p : curve) {
        if (p.x() < 0 || p.y() < 0 || p.x() > scene->flowfield.sizeX-1 || p.y() > scene->flowfield.sizeY-1) return false;
    }
    fitnessScoreAtCreation = evaluate();
    if (!std::isfinite(fitnessScoreAtCreation) || fitnessScoreAtCreation < definition->minScore) return false;
    if (fittedTargetLength <= 0) fittedTargetLength = curve.length();
    spawnTime = scene->currentTime;
    geometryNeedsUpdate = true;
    return true;
}

void EnvCurveInstance::improvePositionning(float iterations)
{
    if (!getDefinition()->optimizePosition || createdManually || !std::isfinite(iterations) || iterations <= 0) return;
    pendingIterations = std::min(1000.f, pendingIterations + iterations);
    const int count = int(pendingIterations); if (!count) return; pendingIterations -= count;
    prepareSnake();
    snake.contour = std::make_shared<Polyline>(curve);
    snake.position = curve.center();
    updateCurve(*snake.runSegmentation(count));
}

float EnvCurveInstance::evaluate()
{
    return survivalReport().score;
}

SurvivalReport EnvCurveInstance::survivalReport()
{
    if (premature || createdManually) return makeSurvivalReport(1);
    double total = 0, supported = 0, weight = 0;
    bool finite = true;
    for (size_t i = 0; i < evaluationPositions.size(); ++i) {
        const float value = EnvObjectInstance::evaluate(evaluationPositions[i]);
        const float w = evaluationWeights[i];
        finite = finite && std::isfinite(value);
        if (std::isfinite(value)) {
            total += w * value;
            if (value >= getDefinition()->minScore) supported += w;
        }
        weight += w;
    }
    auto report = makeSurvivalReport(!finite ? std::numeric_limits<float>::quiet_NaN() : weight > 0 ? float(total/weight) : 0.f);
    report.length = curve.length();
    report.minimumLength = getDefinition()->minimumLength;
    report.supportedFraction = weight > 0 ? float(supported/weight) : 0;
    report.minimumSupport = getDefinition()->minimumSupport;
    if (report.length < report.minimumLength) report.reasons.push_back("insufficient-length");
    if (report.supportedFraction < report.minimumSupport) report.reasons.push_back("insufficient-support");
    if (weight <= 0) report.reasons.push_back("no-evaluation-samples");
    report.alive = report.reasons.empty();
    if (!report.alive && std::isfinite(report.score))
        report.score = std::min(report.score, std::nextafter(report.threshold, -std::numeric_limits<float>::infinity()));
    return report;
}

void EnvCurveInstance::recomputeEvaluationPoints()
{
    // Integrate each actual segment, including both sides of tight corners.
    // This support quadrature is independent of the solver's 256-vertex budget.
    evaluationPositions.clear();
    evaluationWeights.clear();
    for (int i = 0; i < curve.numSegments(); ++i) {
        const auto a = curve.get(i), b = curve.get(i+1);
        const float length = (b-a).norm();
        const int count = std::max(1, int(std::ceil(length / .5f)));
        for (int j = 0; j < count; ++j) {
            evaluationPositions.push_back(a + (b-a) * ((j+.5f)/count));
            evaluationWeights.push_back(length/count);
        }
    }
}

void EnvCurveInstance::applyDeposition(EnvMaterial& material) {
    const auto& rates=getDefinition()->materialDepositionRate;
    const auto found=rates.find(material.name);
    if(found==rates.end())return;
    const auto& exchange=found->second;
    applyMaterialExchange(material,exchange.radius,exchange.rate*computeGrowingState(),exchange.kernel);
}

void EnvCurveInstance::applyAbsorption(EnvMaterial& material) {
    const auto& rates=getDefinition()->materialAbsorptionRate;
    const auto found=rates.find(material.name);
    if(found==rates.end())return;
    const auto& exchange=found->second;
    applyMaterialExchange(material,exchange.radius,-exchange.rate*computeGrowingState(),exchange.kernel);
}

void EnvCurveInstance::applyDepositionOnDeath() {
    const float maturity=computeGrowingState();
    for(const auto& [name,exchange]:getDefinition()->materialDepositionOnDeath) {
        if(exchange.radius==0 || exchange.rate==0 || maturity==0)continue;
        applyMaterialExchange(scene->materials.at(name),exchange.radius,exchange.rate*maturity,exchange.kernel);
    }
}

GridV3& EnvCurveInstance::computeFlowModification(GridV3& waterFlow, float scale)
{
    std::vector<RelativeKelvinlet> relativeFlowsStarting;
    std::vector<RelativeKelvinlet> relativeFlowsEnding;
    std::vector<std::unique_ptr<KelvinletCurve>> relativeCurveFlow;
    for (size_t i = 0; i < this->getDefinition()->startingPointKelvinlets.size(); i++) {
        if (this->getDefinition()->startingPointKelvinlets[i]->valid())
            relativeFlowsStarting.push_back(RelativeKelvinlet(this->getDefinition()->startingPointKelvinlets[i], this->curve.front(), scale));
    }
    for (size_t i = 0; i < this->getDefinition()->endingPointKelvinlets.size(); i++) {
        if (this->getDefinition()->endingPointKelvinlets[i]->valid())
            relativeFlowsEnding.push_back(RelativeKelvinlet(this->getDefinition()->endingPointKelvinlets[i], this->curve.back(), scale));
    }
    for (const auto* modifier : getDefinition()->curveKelvinlets) {
        auto copy = std::unique_ptr<KelvinletCurve>(modifier->clone());
        copy->setCurve(std::shared_ptr<Curve>(curve.clone()));
        if (copy->valid()) relativeCurveFlow.push_back(std::move(copy));
    }
    if (relativeFlowsStarting.empty() && relativeFlowsEnding.empty() && relativeCurveFlow.empty()) return waterFlow;

    const Vector3 initialFlowStarting = waterFlow.interpolate(this->curve.front());
    float flowAngleStarting = curve.getDerivative(0).getSignedAngleWith(Vector3(1, 0, 0)); //initialFlowStarting.getSignedAngleWith(Vector3(1, 0, 0));
    float flowStrengthStarting = initialFlowStarting.length();

    const Vector3 initialFlowEnding = waterFlow.interpolate(this->curve.back());
    float flowAngleEnding = curve.getDerivative(1).getSignedAngleWith(Vector3(1, 0, 0)); // initialFlowEnding.getSignedAngleWith(Vector3(1, 0, 0));
    float flowStrengthEnding = initialFlowEnding.length();

    waterFlow.iterateParallel([&](const Vector3& p) {
        for (const auto& relativeK : relativeFlowsStarting) {
            waterFlow[p] += relativeK.evaluate(p, flowAngleStarting, flowStrengthStarting, true);
        }
        for (const auto& relativeK : relativeFlowsEnding) {
            waterFlow[p] += relativeK.evaluate(p, flowAngleEnding, flowStrengthEnding, true);
        }
        for (const auto& k : relativeCurveFlow) {
            waterFlow[p] += k->evaluate(p) * waterFlow[p].norm(); // Scale with water flow strength // TODO : Scale with "scale" also, for distance scaling
        }
    });
    return waterFlow;
}


/*
ImplicitPatch* EnvCurveInstance::createImplicitPatch(const GridF& _heights, ImplicitPrimitive *previousPrimitive)
{
    if (this->implicitShape == ImplicitPatch::PredefinedShapes::None) {
        previousPrimitive = nullptr;
        return nullptr;
    }
    AABBox box(this->curve.points);
    float growingState = this->computeGrowingState2();
    // float growingState = this->computeGrowingState();
    float height = this->height * growingState;
    Vector3 offset(this->width, this->width, height * .5f);

    ImplicitPrimitive* patch;
    if (previousPrimitive != nullptr) {
        patch = previousPrimitive;
        // BSpline translatedCurve = previousPrimitive->optionalCurve;
        // box = AABBox(translatedCurve.points);
        // box.expand({box.min() - offset, box.max() + offset});
        // std::cout << "Not nullptr box: " << box << std::endl;
        // *previousPrimitive = *ImplicitPatch::createPredefinedShape(this->implicitShape, box.dimensions() + offset, height, translatedCurve, false);
    } else {
        BSpline translatedCurve = this->curve;
        GridF heights = _heights;
        heights.raiseErrorOnBadCoord = false;
        heights.returned_value_on_outside = RETURN_VALUE_ON_OUTSIDE::MIRROR_VALUE;
        for (Vector3& p : translatedCurve) {
            p.z() = heights(p.xy());
        }
        if (height == 0){
            box = AABBox({box.center()});
            offset = Vector3();
        } else {
            box = AABBox(translatedCurve.points);
            box.expand({box.min() - offset, box.max() + offset});
        }
        std::cout << "Nullptr box: " << box << std::endl;
        // translatedCurve.translate(-(box.min() - offset * .5f));
        // translatedCurve.translate(-(box.min()).xy());
        // translatedCurve.translate(Vector3(0, 0, -offset.z() * 0.5f));
        // box = AABBox(translatedCurve.points);
        // box.expand({box.min() - offset, box.max() + offset});
        patch = ImplicitPatch::createPredefinedShape(this->implicitShape, box.dimensions() + offset, height, translatedCurve, false);
    }
    patch->position = (box.min() - offset.xy() * .5f).xy();
    patch->supportDimensions = box.dimensions() + offset;
    patch->material = this->material;
    patch->name = this->name;
    return patch;
}*/
ImplicitPatch* EnvCurveInstance::createImplicitPatch(const GridF& _heights, ImplicitPrimitive *previousPrimitive)
{
    const auto* definition = getDefinition();
    const float growth = computeGrowingState();
    if (growth <= 0.f) return createEmptyGrowthPatch(previousPrimitive);
    if (definition->heightFrom == EnvObject::WATER && definition->implicitShape == ImplicitPatch::ParametricTunnel) {
        if (!scene || curve.size() < 2 || !std::isfinite(definition->width) || definition->width <= 0 ||
            !std::isfinite(definition->height) || definition->height <= 0)
            throw std::invalid_argument("Water-relative curves require finite positive width and height");
        const float radius = definition->width * growth, verticalRadius = definition->height * growth;
        Polyline path = curve;
        // The upper half rises by height; the lower half overlaps the substrate.
        for (auto& p : path) p.z() = _heights.interpolate(p.xy());
        const auto bounds = path.getAABBox();
        const Vector3 origin(std::floor(bounds.min().x()-radius), std::floor(bounds.min().y()-radius),
                             std::floor(bounds.min().z()-verticalRadius));
        const Vector3 upper(std::ceil(bounds.max().x()+radius), std::ceil(bounds.max().y()+radius),
                            std::ceil(bounds.max().z()+verticalRadius));
        path.translate(-origin);
        auto* patch = previousPrimitive ? previousPrimitive : dynamic_cast<ImplicitPrimitive*>(_patch);
        if (!patch) patch = ImplicitPatch::createPredefinedShape(ImplicitPatch::ParametricTunnel,
                                                               upper-origin, radius, path, false);
        patch->predefinedShape = ImplicitPatch::ParametricTunnel;
        patch->dimensions = upper-origin;
        // Extended tunnel parameters: lateral radius, vertical radius, local ceiling.
        patch->parametersProvided = {radius, verticalRadius, scene->absoluteWaterLevel-1.f-origin.z()};
        patch->optionalCurve = path;
        patch->optionalCurve.setClosed(path.isClosed());
        patch->position = origin;
        patch->supportDimensions = patch->dimensions;
        patch->material = definition->material;
        patch->name = definition->name;
        patch->update();
        for (ImplicitPatch* node = patch; node; node = node->parent) node->_cached = false;
        _patch = patch;
        _cachedHeightfield.clear();
        geometryNeedsUpdate = false;
        return patch;
    }
    if (!geometryNeedsUpdate) return _patch;
    if (definition->implicitShape == ImplicitPatch::None) return nullptr;
    const float radius = definition->width * growth;
    const Vector3 offset(radius, radius, radius * .5f);
    Polyline translatedCurve = curve;
    GridF heights = _heights;
    heights.raiseErrorOnBadCoord = false;
    heights.returned_value_on_outside = RETURN_VALUE_ON_OUTSIDE::MIRROR_VALUE;
    float maxHeight = 0.f;
    for (Vector3& p : translatedCurve) {
        p.z() = heights(p.xy());
        maxHeight = std::max(maxHeight, p.z());
    }
    auto box = translatedCurve.getAABBox();
    box.expand({box.min(), box.max() + offset + Vector3(0, 0, maxHeight + 10)});
    translatedCurve.translate(-(box.min() - offset * .5f));
    ImplicitPrimitive* patch = previousPrimitive;
    if (!patch) patch = ImplicitPatch::createPredefinedShape(definition->implicitShape, box.dimensions() + offset, radius, translatedCurve, false);
    else {
        patch->predefinedShape = definition->implicitShape;
        patch->dimensions = box.dimensions() + offset;
        patch->parametersProvided = {radius};
        patch->optionalCurve = translatedCurve;
        patch->update();
    }
    patch->position = (box.min() - offset.xy() * .5f).xy();
    patch->supportDimensions = box.dimensions() + offset;
    patch->material = definition->material;
    patch->name = definition->name;
    for (ImplicitPatch* node = patch; node; node = node->parent) node->_cached = false;
    _patch = patch;
    _cachedHeightfield.clear();
    geometryNeedsUpdate = false;
    return patch;
}

/*GridF EnvCurveInstance::createHeightfield()
{
    return GridF();
}*/

EnvCurveInstance &EnvCurveInstance::translate(const Vector3 &translation)
{
    this->curve.translate(translation);
    for (auto& evaluationPosition : evaluationPositions)
        evaluationPosition.translate(translation);
    this->_cachedFlowModif.clear();
    this->_cachedHeightfield.clear();
    this->geometryNeedsUpdate = true;
    return *this;
}


void EnvCurveInstance::updateCurve(const Curve &newCurve)
{
    /*
    float evaluationPointClosestTime = this->curve.estimateClosestTime(this->evaluationPosition);
    Vector3 relativeDisplacementFromEvaluationToCurve = (this->evaluationPosition - this->curve.getPoint(evaluationPointClosestTime));
    this->evaluationPosition = newCurve.getPoint(evaluationPointClosestTime) + relativeDisplacementFromEvaluationToCurve;*/
    this->curve = newCurve;
    this->curve.setClosed(newCurve.isClosed());
    this->recomputeEvaluationPoints();
    for (auto& k : this->getDefinition()->curveKelvinlets) {
        if (auto asKelvinletCurve = dynamic_cast<KelvinletCurve*>(k)) {
            asKelvinletCurve->setCurve(std::shared_ptr<Curve>(this->curve.clone()));
        }
    }
    this->_cachedFlowModif.clear();
    this->_cachedHeightfield.clear();
    this->_cachedAbsorptionDepositionField.clear();
    this->geometryNeedsUpdate = true;
}

/*
nlohmann::json EnvCurve::toJSON() const
{
    auto json = EnvObject::toJSON();
    json["curve"] = this->curve;
    return json;
}
*/

GridF EnvCurveInstance::createHeightfield()
{
    const auto* definition = getDefinition();
    if (definition->heightFrom != EnvObject::WATER || definition->implicitShape != ImplicitPatch::ParametricTunnel)
        return EnvObjectInstance::createHeightfield();
    auto* patch = dynamic_cast<ImplicitPrimitive*>(_patch);
    if (!patch || patch->predefinedShape == ImplicitPatch::None) return GridF(1,1,1,-100000.f);
    if (!_cachedHeightfield.empty()) return _cachedHeightfield;
    Polyline path(patch->optionalCurve); path.setClosed(curve.isClosed());
    Polyline flat = path; for (auto& p : flat) p.z() = 0;
    const float radius = patch->parametersProvided.at(0), verticalRadius = patch->parametersProvided.at(1);
    const float ceiling = patch->parametersProvided.at(2);
    _cachedHeightfield = GridF(int(std::ceil(patch->dimensions.x()))+1, int(std::ceil(patch->dimensions.y()))+1, 1, -100000.f);
    _cachedHeightfield.iterateParallel([&](const Vector3i& p) {
        const float t = flat.estimateClosestTime(p.xy());
        const float distance2 = (p.xy()-flat.getPoint(t)).norm2();
        if (distance2 >= radius*radius) return;
        const float extent = verticalRadius * std::sqrt(std::max(0.f, 1.f-distance2/(radius*radius)));
        const float center = path.getPoint(t).z();
        const float top = std::min(center+extent, ceiling);
        if (top > center-extent) _cachedHeightfield(p) = patch->position.z()+top;
    });
    return _cachedHeightfield;
}
