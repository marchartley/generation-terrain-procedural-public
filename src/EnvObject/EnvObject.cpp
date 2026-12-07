#include "EnvObject.h"
#include "ExpressionParser.h"

#include "GUIElements/ImageViewer.h"
#include <fstream>
#include <iomanip>
#include <limits>
#include <stdexcept>

#include "EnvObject/EnvPoint.h"
#include "EnvObject/EnvCurve.h"
#include "EnvObject/EnvArea.h"

#include "EnvObject/EnvironmentalScene.h"

#include "serialization/Serializer.h"

EnvObject::EnvObject()
{
    this->snakeParameters = new SnakeSegmentationParameters;
    this->snakeField = new SnakeImageFieldImplicit;
}

EnvObject::~EnvObject()
{

}

EnvObjectInstance::EnvObjectInstance()
    : EnvObjectInstance(nullptr)
{

}
EnvObjectInstance::EnvObjectInstance(EnvObject* definition)
    : definition(definition), scene(definition ? definition->scene : nullptr)
{
    if (definition) maturity = definition->growthDuration > 0.f ? definition->initialMaturity : 1.f;
    if (definition)
        this->snake = SnakeSegmentation(definition->snakeParameters, definition->snakeField);
}

float EnvObjectInstance::computeGrowingState()
{
    return createdManually || !definition || definition->growthDuration == 0.f ? 1.f : maturity;
}

float EnvObjectInstance::growthRate()
{
    if (!definition || createdManually || definition->growthDuration <= 0.f || maturity >= 1.f || evaluationPositions.empty()) return 0.f;
    if (!survivalReport().alive) return 0.f;
    double quality = 0, totalWeight = 0;
    for (size_t i=0;i<evaluationPositions.size();++i) {
        const auto& p=evaluationPositions[i];
        const float weight=evaluationWeights.empty()?1.f:(i<evaluationWeights.size()?evaluationWeights[i]:0.f);
        if(!std::isfinite(weight)||weight<0)return 0.f;
        float value;
        if (definition->contextualGrowthFunction) value = definition->contextualGrowthFunction(p, this);
        else {
            // A viable but marginal habitat grows slowly. Authors can provide a
            // separate normalized response rather than reuse fitness units.
            value = (evaluate(p) - definition->minScore) / std::max(std::abs(definition->minScore), 1e-6f);
        }
        if (!std::isfinite(value)) return 0.f;
        quality += weight*std::clamp(value, 0.f, 1.f);
        totalWeight += weight;
    }
    return (totalWeight>0?float(quality / totalWeight):0.f) * (1.f-definition->initialMaturity) / definition->growthDuration;
}

void EnvObjectInstance::advanceGrowth(float dt, float rate)
{
    if (!std::isfinite(dt) || dt <= 0.f || !std::isfinite(rate) || rate < 0.f)
        throw std::invalid_argument("Growth requires positive finite dt and nonnegative finite rate");
    const float next = float(std::min(1.0, double(maturity) + double(dt) * rate));
    if (next == maturity) return;
    maturity = next;
    geometryNeedsUpdate = true;
    _cachedHeightfield.clear();
    _cachedFlowModif.clear();
}

ImplicitPatch* EnvObjectInstance::createEmptyGrowthPatch(ImplicitPrimitive* previousPrimitive)
{
    auto* patch = previousPrimitive ? previousPrimitive : dynamic_cast<ImplicitPrimitive*>(_patch);
    if (!patch) patch = ImplicitPatch::createPredefinedShape(ImplicitPatch::None, Vector3(1,1,1), 0.f, {}, false);
    patch->predefinedShape = ImplicitPatch::None;
    patch->dimensions = patch->supportDimensions = Vector3(1,1,1);
    patch->parametersProvided = {0.f};
    patch->update();
    for (ImplicitPatch* node = patch; node; node = node->parent) node->_cached = false;
    _patch = patch;
    _cachedHeightfield.clear();
    geometryNeedsUpdate = false;
    return patch;
}

float EnvObjectInstance::computeGrowingState2()
{
    return survivalReport().alive ? 1.f : 0.f;
}

GridF EnvObjectInstance::createHeightfield()
{
    if (_patch) {
        if (auto patch = dynamic_cast<ImplicitPrimitive*>(_patch)) {
            if (_cachedHeightfield.empty() && patch && patch->predefinedShape != ImplicitPatch::NONE) {
                auto previousMaterial = patch->material;
                patch->material = SAND; // Temporarly be solid to get some height (which is then depth...)
                GridF heights(patch->getDimensions().x(), patch->getDimensions().y(), 1);
                heights.iterateParallel([&] (const Vector3& p) {
                    float resolution = .5f;
                    for (float z = 1; z < patch->getDimensions().z() * 1.f; z += resolution) {
                        heights(p) += (patch->evaluate(p.xy() + patch->position + Vector3(0, 0, z)) > 0 ? resolution : 0.f);
                    }
                });
                patch->material = previousMaterial;
                _cachedHeightfield = heights;
            }
        }
    }
    return _cachedHeightfield;
}

std::function<float (const Vector3&)> EnvObject::parseFittingFunction(std::string formula, std::string currentObject, EnvironmentalScene* scene, bool removeSelfInstances, EnvObjectInstance *myObject, bool interpolateScalars)
{
    auto expression = parseContextualFitness(formula, currentObject, scene, removeSelfInstances, interpolateScalars);
    return [expression, myObject](const Vector3& pos) { return expression(pos, myObject); };
}

void EnvObject::compileFitnessFunction(EnvironmentalScene* scene)
{
    contextualFitnessFunction = parseContextualFitness(s_FitnessFunction, name, scene);
    fitnessFunction = [expression = contextualFitnessFunction](const Vector3& pos) {
        return expression(pos, nullptr);
    };
}

void EnvObject::compileFittingFunction(EnvironmentalScene* scene)
{
    contextualFittingFunction = parseContextualFitness(s_FittingFunction, name, scene, false, true);
    fittingFunction = [expression = contextualFittingFunction](const Vector3& pos) { return expression(pos, nullptr); };
}

EnvObject::ContextualFitness EnvObject::parseContextualFitness(std::string formula, std::string currentObject,
                                                              EnvironmentalScene* scene, bool removeSelfInstances, bool interpolateScalars)
{
    formula = toLower(formula);
    if (formula == "")
        return [](const Vector3&, const EnvObjectInstance*) { return 0.f; };

    std::map<std::string, Variable> variables;
    for (auto& [name, obj] : scene->availableObjects) {
        variables[name] = Vector3::invalid;
        variables[name + ".center"] = Vector3::invalid;
        variables[name + ".start"] = Vector3::invalid;
        variables[name + ".end"] = Vector3::invalid;
        variables[name + ".normal"] = Vector3::invalid;
        variables[name + ".dir"] = Vector3::invalid;
        variables[name + ".inside"] = float();
        variables[name + ".curvature"] = float();
        variables[name + ".presence"] = float();
    }

    variables["current"] = Vector3::invalid;
    variables["current.center"] = Vector3::invalid;
    variables["current.start"] = Vector3::invalid;
    variables["current.end"] = Vector3::invalid;
    variables["current.normal"] = Vector3::invalid;
    variables["current.dir"] = Vector3::invalid;
    variables["current.vel"] = float();
    variables["current.gradient"] = Vector3::invalid;
    variables["depth"] = float();
    variables["depth.gradient"] = Vector3::invalid;
    for (const std::string prefix : {"substrate.", "surface."}) {
        variables[prefix+"depth"] = float();
        variables[prefix+"depth.gradient"] = Vector3::invalid;
    }
    variables["fracture"] = float();
    variables["fracture.gradient"] = Vector3::invalid;
    for (auto& [matName, material] : scene->materials) {
        variables[matName] = float();
        variables[matName + ".gradient"] = Vector3::invalid;
    }

    ExpressionParser parser;
    variables["currenttime"] = float();
    variables["spawntime"] = float();
    variables["pos"] = Vector3::invalid;
    if (!parser.validate(formula, variables, false)) {
        throw std::runtime_error("The formula " + formula + " is not valid for object '" + currentObject + "'");
    }
    std::set<std::string> neededVariables = parser.extractAllVariables(formula);
    // Resolve dependencies once. Scene maps may be replaced on reload/reset, so
    // retain names and types rather than pointers into grids or their storage.
    VariableMap defaults;
    for (const auto& name : neededVariables) {
        auto found = variables.find(name);
        if (found != variables.end()) defaults.emplace(name, found->second);
    }
    auto expression = parser.parse(formula, variables);
    return [expression, defaults, currentObject, removeSelfInstances, scene, interpolateScalars](const Vector3& pos, const EnvObjectInstance* instance) -> float {
        VariableMap vars = defaults;
        const auto current = scene->allVectorProperties.find("current");
        const bool observedCurrent = current != scene->allVectorProperties.end() && !current->second.empty();
        const auto object = scene->availableObjects.find(currentObject);
        const EnvObject* depthDefinition = instance ? instance->getDefinition() :
            object == scene->availableObjects.end() ? nullptr : object->second;
        for (auto& [name, value] : vars) {
            if (name == "pos") {
                value = pos;
            } else if (name == "currenttime") {
                value = float(scene->currentTime);
            } else if (name == "spawntime") {
                value = float(instance ? std::min(scene->currentTime, instance->spawnTime) : scene->currentTime);
            } else if (observedCurrent && (name == "current" || name == "current.dir" || name == "current.vel" || name == "current.gradient")) {
                const Vector3 flow = scene->currentAt(pos, instance, interpolateScalars);
                if (name == "current.vel") value = flow.norm();
                else if (name == "current.dir") value = flow.normalized();
                else if (name == "current.gradient") value = scene->currentGradientAt(pos, instance, interpolateScalars);
                else value = flow;
            } else if (name == "depth") {
                const auto* grid = scene->depthField(depthDefinition);
                if (grid) value = interpolateScalars ? grid->interpolate(pos) : (*grid)(pos);
            } else if (name == "depth.gradient") {
                const bool substrate = depthDefinition && depthDefinition->habitatDepth == "substrate";
                auto grid = scene->allVectorProperties.find(substrate ? "substrate.depth.gradient" : "depth.gradient");
                if (grid != scene->allVectorProperties.end() && !grid->second.empty()) value = grid->second(pos);
            } else if (name.size() > 9 && name.compare(name.size()-9, 9, ".presence") == 0) {
                value = scene->presenceAt(name.substr(0, name.size()-9), pos, instance, interpolateScalars);
            } else if (removeSelfInstances && !currentObject.empty() &&
                       (name == currentObject || startsWith(name, currentObject + "."))) {
                // Keep the typed absent-object value from defaults.
            } else if (std::holds_alternative<Vector3>(value)) {
                auto found = scene->allVectorProperties.find(name);
                if (found != scene->allVectorProperties.end() && !found->second.empty()) value = found->second(pos);
            } else {
                auto found = scene->allScalarProperties.find(name);
                if (found != scene->allScalarProperties.end() && !found->second.empty())
                    value = interpolateScalars ? found->second.interpolate(pos) : found->second(pos);
            }
        }
        return expression(vars);
    };
}

void EnvObject::updateFittingFunction()
{
    if (this->s_FittingFunction != "") {
        this->snakeField->imageField = this->fittingFunction;
        this->snakeField->gradientField = gradientFromFieldFunction(this->fittingFunction);
    } else {
        std::cout << "Warning: '" << name << "' has no fitting function defined, using the fitness." << std::endl;

        this->snakeField->imageField = this->fitnessFunction;
        this->snakeField->gradientField = gradientFromFieldFunction(this->fitnessFunction);
    }
}

float EnvObjectInstance::evaluate(const Vector3 &position)
{
    const auto* definition = getDefinition();
    if (definition->contextualFitnessFunction)
        return definition->contextualFitnessFunction(position.xy(), this);
    return definition->fitnessFunction(position.xy());
}

float EnvObjectInstance::evaluateFitting(const Vector3& position)
{
    const auto* definition = getDefinition();
    if (definition->s_FittingFunction.empty()) return evaluate(position);
    return definition->contextualFittingFunction ? definition->contextualFittingFunction(position.xy(), this)
                                               : definition->fittingFunction(position.xy());
}

float EnvObjectInstance::evaluate()
{
    return survivalReport().score;
}

SurvivalReport EnvObjectInstance::makeSurvivalReport(float mean)
{
    SurvivalReport report;
    report.meanFitness = report.score = mean;
    report.threshold = getDefinition()->minScore;
    report.depthReference = getDefinition()->habitatDepth;
    report.time = scene ? scene->currentTime : 0;
    report.habitatRevision = scene ? scene->habitatRevision : 0;
    report.minimumDepth = report.maximumDepth = std::numeric_limits<float>::quiet_NaN();
    const GridF* depth = scene ? scene->depthField(getDefinition()) : nullptr;
    if (depth && !evaluationPositions.empty()) {
        report.minimumDepth = std::numeric_limits<float>::infinity();
        report.maximumDepth = -report.minimumDepth;
        for (const auto& p : evaluationPositions) {
            const float value = depth->interpolate(p);
            report.minimumDepth = std::min(report.minimumDepth, value);
            report.maximumDepth = std::max(report.maximumDepth, value);
        }
    }
    if (createdManually || premature) {
        report.alive = true;
        report.score = 1;
        return report;
    }
    if (!std::isfinite(mean)) report.reasons.push_back("nonfinite-fitness");
    else if (mean <= report.threshold) report.reasons.push_back("low-mean-fitness");
    if (!report.reasons.empty() && report.minimumDepth <= 0) report.reasons.push_back("unsuitable-depth: exposed");
    report.alive = report.reasons.empty();
    if (!report.alive) {
        const float rejected = std::nextafter(report.threshold, -std::numeric_limits<float>::infinity());
        report.score = std::isfinite(mean) ? std::min(mean, rejected) : rejected;
    }
    return report;
}

SurvivalReport EnvObjectInstance::survivalReport()
{
    if (premature || createdManually) return makeSurvivalReport(1);
    double total = 0;
    for (const auto& p : evaluationPositions) total += evaluate(p);
    auto report = makeSurvivalReport(evaluationPositions.empty() ? 0.f : float(total / evaluationPositions.size()));
    if (evaluationPositions.empty()) {
        report.alive = false;
        report.score = std::nextafter(report.threshold, -std::numeric_limits<float>::infinity());
        report.reasons.push_back("no-evaluation-samples");
    }
    return report;
}

std::string SurvivalReport::describe() const
{
    std::ostringstream out;
    out << std::setprecision(8) << "snapshot=" << habitatRevision << " time=" << time
        << " depth-reference=" << depthReference << " depth=[" << minimumDepth << "," << maximumDepth
        << "] mean=" << meanFitness << " score=" << score << " threshold=" << threshold
        << " area=" << area << " minimum-area=" << minimumArea
        << " length=" << length << " minimum-length=" << minimumLength
        << " support=" << supportedFraction << " minimum-support=" << minimumSupport << " reasons=";
    for (size_t i = 0; i < reasons.size(); ++i) out << (i ? ", " : "") << reasons[i];
    if (reasons.empty()) out << "viable";
    return out.str();
}

void EnvObjectInstance::die()
{
    this->applyDepositionOnDeath();
}

void MaterialKernel::validate(float radius,float rate) const {
    if(!std::isfinite(radius)||radius<0 || !std::isfinite(rate) ||
       (profile!=Uniform && profile!=Gaussian) || !std::isfinite(width)||width<=0 || width>1)
        throw std::invalid_argument("Invalid material kernel radius, rate, profile or width (0 < width <= 1)");
}

double MaterialKernel::value(double squaredDistance,double radius) const {
    if(radius<=0 || squaredDistance>=radius*radius || !std::isfinite(squaredDistance))return 0;
    if(profile==Uniform)return 1;
    const double exponent=.5/(double(width)*width);
    // expm1 avoids cancellation near the cutoff. Peak 1, cutoff 0.
    const double t=std::max(0.0,squaredDistance)/(radius*radius);
    return std::exp(-exponent*t)*(-std::expm1(-exponent*(1-t)))/(-std::expm1(-exponent));
}

void EnvObjectInstance::applyMaterialExchange(EnvMaterial& material,float radius,float rate,const MaterialKernel& kernel) const {
    kernel.validate(radius,rate);
    if(radius==0 || rate==0 || material.currentState.empty())return;
    std::vector<Vector3> footprint;
    bool filled=false,closed=false;
    if(const auto* point=dynamic_cast<const EnvPointInstance*>(this))footprint={point->position.xy()};
    else if(const auto* curve=dynamic_cast<const EnvCurveInstance*>(this)){
        footprint=curve->curve.getPath();closed=curve->curve.isClosed();
    } else if(const auto* area=dynamic_cast<const EnvAreaInstance*>(this)){
        if(!area->curve.curve)return;
        footprint=area->curve.curve->getPath();filled=closed=true;
    }
    if(footprint.empty())return;
    float xmin=footprint[0].x(),xmax=xmin,ymin=footprint[0].y(),ymax=ymin;
    for(auto& p:footprint){
        if(!p.isValid())throw std::invalid_argument("Nonfinite material kernel footprint");
        p=p.xy();xmin=std::min(xmin,p.x());xmax=std::max(xmax,p.x());ymin=std::min(ymin,p.y());ymax=std::max(ymax,p.y());
    }
    // Clip before integer conversion/allocation. Fractional skeleton positions are
    // evaluated directly in world space, never rounded through a temporary grid.
    const int x0=int(std::clamp(std::floor(double(xmin)-radius),0.0,double(material.currentState.sizeX)));
    const int x1=int(std::clamp(std::ceil(double(xmax)+radius),-1.0,double(material.currentState.sizeX-1)));
    const int y0=int(std::clamp(std::floor(double(ymin)-radius),0.0,double(material.currentState.sizeY)));
    const int y1=int(std::clamp(std::ceil(double(ymax)+radius),-1.0,double(material.currentState.sizeY-1)));
    const int segments=closed?int(footprint.size()):int(footprint.size())-1;
    #pragma omp parallel for collapse(2)
    for(int y=y0;y<=y1;++y)for(int x=x0;x<=x1;++x){
        const Vector3 p(x,y);
        double distance=std::numeric_limits<double>::infinity();
        if(filled && RegionQuadrature::contains(footprint,p))distance=0;
        else if(footprint.size()==1)distance=(p-footprint[0]).norm2();
        else for(int i=0;i<segments;++i){
            const auto& a=footprint[i];const auto delta=footprint[(i+1)%footprint.size()]-a;
            const double length=delta.norm2();
            const double t=length>0?std::clamp(double((p-a).dot(delta))/length,0.0,1.0):0;
            distance=std::min(distance,double((p-a-delta*t).norm2()));
        }
        const float amount=float(rate*kernel.value(distance,radius));
        // Materials are XY fields; multi-layer grids receive the same planar
        // footprint on each layer, not a claim of volumetric transport.
        for(size_t z=0;z<material.currentState.sizeZ;++z)material.currentState(x,y,z)+=amount;
    }
}
