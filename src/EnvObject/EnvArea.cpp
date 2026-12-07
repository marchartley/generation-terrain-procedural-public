#include "EnvArea.h"
#include <limits>
#include "EnvObject/EnvironmentalScene.h"

#include "serialization/Serializer.h"

EnvArea::EnvArea()
    : EnvObject()
{

}

EnvObjectInstance* EnvArea::instantiate()
{
    auto newObject = new EnvAreaInstance(this);
    return newObject;
}

EnvArea *EnvArea::clone() const
{
    return new EnvArea(*this);
}

void EnvArea::clearKelvinlets()
{
    for (auto& k : curveKelvinlets) {
        delete k;
    }
    curveKelvinlets.clear();
}
EnvAreaInstance::EnvAreaInstance()
    : EnvAreaInstance(nullptr)
{

}
EnvAreaInstance::EnvAreaInstance(EnvArea* definition)
    : EnvObjectInstance(definition)
{
    if(definition)relaxationParameters=*definition->snakeParameters;
    bindSnake();
}

float EnvAreaInstance::getSqrDistance(const Vector3 &position)
{
    if(!curve.curve || curve.curve->size()<3)return std::numeric_limits<float>::infinity();
    return (position - this->curve.curve->estimateClosestPos(position)).norm2() * (this->curve.containsXY(position, false) ? -1.f : 1.f);
}

std::map<std::string, Vector3> EnvAreaInstance::getAllProperties(const Vector3 &position) const
{
    float closestTime = this->curve.curve->estimateClosestTime(position);
    Vector3 closestPos = this->curve.curve->getPoint(closestTime);
    return {
        {"default", closestPos},
        {"center", quadrature.valid ? evaluationCenter : this->curve.curve->center()},
        {"start", Vector3::invalid},
        {"end", Vector3::invalid},
        {"inside", (this->curve.containsXY(position, false) ? Vector3(true) : Vector3(false))},
        {"normal", this->curve.curve->getNormal(closestTime)},
        {"dir", Vector3::invalid},
        {"curvature", Vector3(this->curve.curve->getCurvature(closestTime), 0, 0)}
    };
}

namespace {
std::vector<Vector3> areaVertices(const Curve& input,float spacing) {
    if(!std::isfinite(spacing)||spacing<=0)return {};
    for(const auto& p:input)if(!p.isValid())return {};
    if(!std::isfinite(input.length()))return {};
    std::vector<Vector3> points;
    if(dynamic_cast<const Polyline*>(&input)) points=input.getPath();
    else points=input.getPath(std::clamp(int(std::ceil(input.length()/spacing)),8,256));
    for(auto& p:points){if(!p.isValid())return {};p=p.xy();}
    if(points.size()>1 && (points.front()-points.back()).norm2()<1e-12f)points.pop_back();
    return points;
}
}

void EnvAreaInstance::bindSnake() {
    snake.params=&relaxationParameters;
    snake.field=&fittingField;
    snake.regionObjective=[this](const Curve& c){return fittingObjective(c);};
}

bool EnvAreaInstance::validRegion(const std::vector<Vector3>& points) const {
    if(!RegionQuadrature::validBoundary(points))return false;
    if(scene && !scene->flowfield.empty()) for(const auto& p:points)
        if(p.x()<0 || p.y()<0 || p.x()>scene->flowfield.sizeX-1 || p.y()>scene->flowfield.sizeY-1)return false;
    return true;
}

EnvAreaInstance *EnvAreaInstance::clone() {
    auto* self=new EnvAreaInstance(*this);
    self->curve=Contour(*curve.curve);
    self->_patch=nullptr;self->geometryNeedsUpdate=true;
    if(snake.contour)self->snake.contour.reset(snake.contour->clone());
    self->bindSnake();
    return self;
}

void EnvAreaInstance::prepareSnake() {
    relaxationParameters=*getDefinition()->snakeParameters;
    relaxationParameters.collapseFirstAndLastPoint=true;
    if(relaxationParameters.targetArea<=0)relaxationParameters.targetArea=getDefinition()->length*getDefinition()->width;
    const auto mode=getDefinition()->effectiveEvaluationMode();
    relaxationParameters.imageInsideCoef=mode==EnvArea::INTERIOR?1.f:mode==EnvArea::COMBINED?getDefinition()->interiorWeight:0.f;
    relaxationParameters.imageBordersCoef=1.f-relaxationParameters.imageInsideCoef;
    GridF image(scene->flowfield.getDimensions());
    image.iterate([&](const Vector3i& p){const float v=evaluateFitting(p);image(p)=std::isfinite(v)?v:0.f;});
    if(relaxationParameters.smoothingRadius>0)image=image.gaussianSmooth(relaxationParameters.smoothingRadius,true);
    fittingField=SnakeImageFieldExplicit(image);
    bindSnake();snake.stepSize=std::min(.5f,relaxationParameters.sampleSpacing*.5f);
}

double EnvAreaInstance::fittingObjective(const Curve& candidate) const {
    const auto points=candidate.getPath();
    if(!validRegion(points))return -std::numeric_limits<double>::infinity();
    const auto mode=getDefinition()->effectiveEvaluationMode();
    const double insideFraction=mode==EnvArea::INTERIOR?1:mode==EnvArea::COMBINED?getDefinition()->interiorWeight:0;
    double border=0,perimeter=0,inside=0,area=0;
    if(insideFraction<1) {
        const bool persistent=points.size()==quadrature.vertices.size();
        if(persistent)for(const auto& s:quadrature.boundary){
            const auto& t=s.indices;
            const auto p=points[t[0]]*s.barycentric.x()+points[t[1]]*s.barycentric.y();
            if(!fittingField.valid(p))return -std::numeric_limits<double>::infinity();
            const double w=(points[t[0]]-points[t[1]]).norm()*s.fraction;
            border+=w*fittingField.getImage(p);perimeter+=w;
        }
        else for(size_t i=0;i<points.size();++i){
            const auto& a=points[i];const auto& b=points[(i+1)%points.size()];
            const double length=(b-a).norm();const int n=std::max(1,int(std::ceil(length/getDefinition()->evaluationSpacing)));
            for(int j=0;j<n;++j)border+=length/n*fittingField.getImage(a+(b-a)*((j+.5f)/n));
            perimeter+=length;
        }
    }
    if(insideFraction>0) {
        auto q=quadrature;
        if(q.spacing!=getDefinition()->evaluationSpacing || !q.transport(points))q=RegionQuadrature::build(points,getDefinition()->evaluationSpacing);
        if(!q.valid)return -std::numeric_limits<double>::infinity();
        for(const auto& s:q.interior){
            if(!fittingField.valid(s.position))return -std::numeric_limits<double>::infinity();
            inside+=s.weight*fittingField.getImage(s.position);area+=s.weight;
        }
    }
    return (insideFraction>0?insideFraction*inside/area:0)+(insideFraction<1?(1-insideFraction)*border/perimeter:0);
}

bool EnvAreaInstance::placeInTerrain(const Vector3& seed) {
    if(!scene || !seed.isValid())return false;
    const auto previous=*this;
    const auto* definition=getDefinition();
    const double target=definition->snakeParameters->targetArea>0?definition->snakeParameters->targetArea:definition->length*definition->width;
    if(!std::isfinite(target)||target<=0)return false;
    float radius=std::sqrt(target/3.141592653589793)*.5;
    radius=std::min(radius,.9f*std::min({seed.x(),seed.y(),float(scene->flowfield.sizeX-1)-seed.x(),float(scene->flowfield.sizeY-1)-seed.y()}));
    if(radius<=1e-5f)return false;
    if(!updateCurve(Contour::circle(radius,seed.xy(),20)))return false;
    prepareSnake();snake.position=seed.xy();
    auto fitted=snake.runSegmentation(std::shared_ptr<Curve>(curve.curve->clone()),100);
    if(!placeInTerrain(*fitted)){*this=previous;bindSnake();return false;}
    return true;
}

bool EnvAreaInstance::placeInTerrain(const Curve& seed) {return placeInTerrain(Contour(seed));}

bool EnvAreaInstance::placeInTerrain(const Contour& seed) {
    const auto previous=*this;
    if(!updateCurve(seed))return false;
    const auto report=survivalReport();
    if(!report.alive){*this=previous;bindSnake();return false;}
    fitnessScoreAtCreation=report.meanFitness;
    spawnTime=scene?scene->currentTime:0;
    return true;
}

void EnvAreaInstance::improvePositionning(float steps) {
    if(!getDefinition()->optimizePosition || createdManually || !scene || !std::isfinite(steps) || steps<=0 || !quadrature.valid)return;
    pendingIterations=std::min(1000.f,pendingIterations+steps);
    const int count=int(pendingIterations);if(!count)return;pendingIterations-=count;
    // Resolve the boundary once; preserve corners and make the integration cage
    // agree with the solver's vertex layout before finite-difference probes.
    auto resolved=SnakeSegmentation::discretize(*curve.curve,getDefinition()->snakeParameters->sampleSpacing);
    if(!updateCurve(Contour(*resolved)))return;
    prepareSnake();snake.contour.reset(curve.curve->clone());snake.position=curve.curve->center();
    updateCurve(Contour(*snake.runSegmentation(count)));
}

void EnvAreaInstance::recomputeEvaluationPoints() {
    evaluationPositions.clear();evaluationWeights.clear();
    if(!definition || !curve.curve)return;
    const auto points=curve.curve->getPath();
    if(!validRegion(points)){quadrature={};return;}
    bool same=quadrature.valid && quadrature.spacing==getDefinition()->evaluationSpacing && points.size()==quadrature.vertices.size();
    if(same)for(size_t i=0;i<points.size();++i)if(points[i].x()!=quadrature.vertices[i].x() || points[i].y()!=quadrature.vertices[i].y()){same=false;break;}
    if(!same){quadrature=RegionQuadrature::build(points,getDefinition()->evaluationSpacing);++samplingGeneration;}
    if(!quadrature.valid)return;
    double cx=0,cy=0;
    for(const auto& sample:quadrature.interior){cx+=sample.weight*sample.position.x();cy+=sample.weight*sample.position.y();}
    evaluationCenter=Vector3(cx/quadrature.area,cy/quadrature.area);
    const auto mode=getDefinition()->effectiveEvaluationMode();
    const double inside=mode==EnvArea::INTERIOR?1:mode==EnvArea::COMBINED?getDefinition()->interiorWeight:0;
    auto append=[&](const auto& samples,double fraction,double total){
        if(fraction<=0 || total<=0)return;
        for(const auto& s:samples){evaluationPositions.push_back(s.position);evaluationWeights.push_back(float(fraction*s.weight/total));}
    };
    append(quadrature.boundary,1-inside,quadrature.perimeter);
    append(quadrature.interior,inside,quadrature.area);
    bindSnake();
}

float EnvAreaInstance::evaluate() {return survivalReport().score;}

SurvivalReport EnvAreaInstance::survivalReport() {
    const bool pinned=createdManually || premature;
    double sum=0,weight=0,supported=0;bool finite=true;
    if(!pinned)for(size_t i=0;i<evaluationPositions.size();++i){
        const float v=EnvObjectInstance::evaluate(evaluationPositions[i]);
        const float w=i<evaluationWeights.size()?evaluationWeights[i]:0;
        finite=finite && std::isfinite(v) && std::isfinite(w) && w>=0;
        if(std::isfinite(v)&&std::isfinite(w)&&w>=0){sum+=w*v;weight+=w;if(v>getDefinition()->minScore)supported+=w;}
    }
    auto report=makeSurvivalReport(pinned?1.f:!finite?std::numeric_limits<float>::quiet_NaN():weight>0?float(sum/weight):0.f);
    report.area=float(quadrature.area);report.minimumArea=getDefinition()->minimumArea;
    report.supportedFraction=pinned?1.f:weight>0?float(supported/weight):0.f;
    report.minimumSupport=getDefinition()->minimumSupport;
    if(!curve.curve || !curve.curve->isClosed() || !quadrature.valid || !validRegion(curve.curve->getPath()))report.reasons.push_back("invalid-region");
    const auto pose=curve.curve?curve.curve->getPath():std::vector<Vector3>{};
    bool currentSamples=pose.size()==quadrature.vertices.size();
    if(currentSamples)for(size_t i=0;i<pose.size();++i)if(pose[i].x()!=quadrature.vertices[i].x() || pose[i].y()!=quadrature.vertices[i].y() || pose[i].z()!=quadrature.vertices[i].z()){currentSamples=false;break;}
    if(!currentSamples)report.reasons.push_back("stale-region-samples");
    if(!pinned && report.area<report.minimumArea)report.reasons.push_back("insufficient-area");
    if(!pinned && report.supportedFraction<report.minimumSupport)report.reasons.push_back("insufficient-support");
    if(!pinned && weight<=0)report.reasons.push_back("no-evaluation-samples");
    report.alive=report.reasons.empty();
    if(!report.alive && std::isfinite(report.score))report.score=std::min(report.score,std::nextafter(report.threshold,-std::numeric_limits<float>::infinity()));
    return report;
}

void EnvAreaInstance::applyDeposition(EnvMaterial& material) {
    const auto& rates=getDefinition()->materialDepositionRate;
    const auto found=rates.find(material.name);
    if(found==rates.end())return;
    const auto& exchange=found->second;
    applyMaterialExchange(material,exchange.radius,exchange.rate*computeGrowingState(),exchange.kernel);
}

void EnvAreaInstance::applyAbsorption(EnvMaterial& material) {
    const auto& rates=getDefinition()->materialAbsorptionRate;
    const auto found=rates.find(material.name);
    if(found==rates.end())return;
    const auto& exchange=found->second;
    applyMaterialExchange(material,exchange.radius,-exchange.rate*computeGrowingState(),exchange.kernel);
}

void EnvAreaInstance::applyDepositionOnDeath() {
    const float maturity=computeGrowingState();
    for(const auto& [name,exchange]:getDefinition()->materialDepositionOnDeath) {
        if(exchange.radius==0 || exchange.rate==0 || maturity==0)continue;
        applyMaterialExchange(scene->materials.at(name),exchange.radius,exchange.rate*maturity,exchange.kernel);
    }
}

GridV3& EnvAreaInstance::computeFlowModification(GridV3& waterFlow, float scale)
{
    std::vector<std::unique_ptr<KelvinletCurve>> evaluatedCurveKelvinlets;
    for (const auto* modifier : getDefinition()->curveKelvinlets) {
        auto copy = std::unique_ptr<KelvinletCurve>(modifier->clone());
        copy->setCurve(std::shared_ptr<Curve>(curve.curve->clone()));
        if (copy->valid()) evaluatedCurveKelvinlets.push_back(std::move(copy));
    }
    if (evaluatedCurveKelvinlets.empty()) return waterFlow;
    waterFlow.iterateParallel([&](const Vector3& p) {
        for (const auto& k : evaluatedCurveKelvinlets) {
            waterFlow[p] += k->evaluate(p) * waterFlow[p].norm();
        }
    });
    return waterFlow;
}

ImplicitPatch* EnvAreaInstance::createImplicitPatch(const GridF &heights, ImplicitPrimitive* previousPrimitive)
{
    if (!geometryNeedsUpdate) return this->_patch;

    if (this->getDefinition()->implicitShape == ImplicitPatch::PredefinedShapes::None) {
        previousPrimitive = nullptr;
        return nullptr;
    }
    Polyline translatedCurve(*this->curve.curve);
    for (Vector3& p : translatedCurve) {
        p.z() = heights(p.xy());
    }
    AABBox box = translatedCurve.getAABBox();
    float growingState = computeGrowingState();
    if (growingState <= 0.f) return createEmptyGrowthPatch(previousPrimitive);
    Vector3 offset(this->getDefinition()->width * growingState, this->getDefinition()->width * growingState, this->getDefinition()->height * growingState);
    translatedCurve.translate(-(box.min() - offset * .5f));
    box.expand(box.max() + Vector3(0, 0, this->getDefinition()->height * growingState));
    ImplicitPrimitive* patch;
    if (previousPrimitive != nullptr) {
        patch = previousPrimitive;
        patch->predefinedShape = getDefinition()->implicitShape;
        patch->dimensions = box.dimensions() + offset;
        patch->parametersProvided = {getDefinition()->height * growingState};
        patch->optionalCurve = translatedCurve;
        patch->update();
    } else {
        patch = ImplicitPatch::createPredefinedShape(this->getDefinition()->implicitShape, box.dimensions() + offset, this->getDefinition()->height * growingState, translatedCurve, true);
    }
    patch->position = (box.min() - offset.xy() * .5f).xy();
    // patch->position.z() += heights(patch->position.xy());
    patch->supportDimensions = box.dimensions() + offset;
    patch->material = this->getDefinition()->material;
    patch->name = this->getDefinition()->name;
    for (ImplicitPatch* node = patch; node; node = node->parent) node->_cached = false;
    this->_patch = patch;
    this->_cachedHeightfield.clear();
    this->geometryNeedsUpdate = false;
    return patch;
}
/*
GridF EnvAreaInstance::createHeightfield()
{
    if (_cachedHeightfield.empty()) {
        auto patch = dynamic_cast<ImplicitPrimitive*>(_patch);
        GridF heights(patch->getDimensions().x, patch->getDimensions().y, 1);
        heights.iterateParallel([&] (const Vector3& p) {
            for (int i = 1; i < height; i++) {
                heights(p) += (patch->evaluate(p.xy() + patch->position.xy() + Vector3(0, 0, i)) > 0 ? 1.f : 0.f);
            }
        });
        _cachedHeightfield = heights;
    }
    return _cachedHeightfield;
}
*/
EnvAreaInstance &EnvAreaInstance::translate(const Vector3& translation) {
    if(!translation.isValid() || !curve.curve)return *this;
    const auto shift=translation.xy();
    auto points=curve.curve->getPath();for(auto& p:points)p+=shift;
    if(!validRegion(points))return *this;
    curve=Contour(Polyline(points));
    evaluationCenter+=shift;
    for(auto& p:evaluationPositions)p+=shift;
    for(auto& p:quadrature.vertices)p+=shift;
    for(auto& p:quadrature.referenceVertices)p+=shift;
    for(auto& p:quadrature.interior)p.position+=shift;
    for(auto& p:quadrature.boundary)p.position+=shift;
    _cachedFlowModif.clear();_cachedHeightfield.clear();_cachedAbsorptionDepositionField.clear();geometryNeedsUpdate=true;
    return *this;
}

bool EnvAreaInstance::updateCurve(const Contour& input) {
    if(!definition || !input.curve || !std::isfinite(getDefinition()->evaluationSpacing) || getDefinition()->evaluationSpacing<=0)return false;
    auto points=areaVertices(*input.curve,getDefinition()->snakeParameters->sampleSpacing);
    if(!validRegion(points))return false;
    auto next=quadrature;
    const bool rebuilt=next.spacing!=getDefinition()->evaluationSpacing || !next.transport(points);
    if(rebuilt)next=RegionQuadrature::build(points,getDefinition()->evaluationSpacing);
    if(!next.valid)return false;
    if(rebuilt)++samplingGeneration;
    curve=Contour(Polyline(points));quadrature=std::move(next);
    recomputeEvaluationPoints();
    _cachedFlowModif.clear();_cachedHeightfield.clear();_cachedAbsorptionDepositionField.clear();geometryNeedsUpdate=true;
    return true;
}
