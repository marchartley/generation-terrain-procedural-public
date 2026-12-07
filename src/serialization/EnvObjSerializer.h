#ifndef ENVOBJSERIALIZER_H
#define ENVOBJSERIALIZER_H

#include "EnvObject/EnvObject.h"
#include "EnvObject/EnvPoint.h"
#include "EnvObject/EnvCurve.h"
#include "EnvObject/EnvArea.h"
#include "EnvObject/EnvMaterial.h"
#include "EnvObject/EnvironmentalScene.h"

#include "Utils/json.h"

template <class Json>
void to_json(Json& json, const EnvObject& obj);
template <class Json>
void to_json(Json& json, const EnvPoint& obj);
template <class Json>
void to_json(Json& json, const EnvCurve& obj);
template <class Json>
void to_json(Json& json, const EnvArea& obj);
template <class Json>
void to_json(Json& json, const EnvObjectInstance& obj);
template <class Json>
void to_json(Json& json, const EnvPointInstance& obj);
template <class Json>
void to_json(Json& json, const EnvCurveInstance& obj);
template <class Json>
void to_json(Json& json, const EnvAreaInstance& obj);
template <class Json>
void to_json(Json& json, const EnvMaterial& material);

template <class Json>
void to_json(Json& json, const DepositionRate& depos);
template <class Json>
void to_json(Json& json, const AbsorptionRate& absorb);

template <class Json>
void to_json(Json& json, const EnvObject::HeightmapFrom& heightfrom);

template <class Json>
void to_json(Json& json, const ImplicitPatch::PredefinedShapes& predefinedShape);

template <class Json>
void to_json(Json& json, const TerrainTypes& material);

template <class Json>
void from_json(const Json& json, EnvObject& obj);
template <class Json>
void from_json(const Json& json, EnvPoint& obj);
template <class Json>
void from_json(const Json& json, EnvCurve& obj);
template <class Json>
void from_json(const Json& json, EnvArea& obj);
template <class Json>
void from_json(const Json& json, EnvObjectInstance& obj);
template <class Json>
void from_json(const Json& json, EnvPointInstance& obj);
template <class Json>
void from_json(const Json& json, EnvCurveInstance& obj);
template <class Json>
void from_json(const Json& json, EnvAreaInstance& obj);
template <class Json>
void from_json(const Json& json, EnvMaterial& material);

template <class Json>
void from_json(const Json& json, DepositionRate& depos);
template <class Json>
void from_json(const Json& json, AbsorptionRate& absorb);

template <class Json>
void from_json(const Json& json, EnvObject::HeightmapFrom& heightfrom);

template <class Json>
void from_json(const Json& json, ImplicitPatch::PredefinedShapes& predefinedShape);

template <class Json>
void from_json(const Json& json, TerrainTypes& material);





template <class Json>
void to_json(Json& json, const EnvObject* envObject);

template <class Json>
void from_json(const Json& json, EnvObject*& envObject);


template <class Json>
void to_json(Json& json, const EnvObjectInstance* envObject);

template <class Json>
void from_json(const Json& json, EnvObjectInstance*& envObject);
























#include "Serializer.h"





template<class Json>
void to_json(Json& json,const RegionQuadrature::Sample& sample) {
    json={{"indices",sample.indices},{"barycentric",sample.barycentric},{"fraction",sample.fraction}};
}
template<class Json>
void from_json(const Json& json,RegionQuadrature::Sample& sample) {
    sample.indices=json.at("indices").template get<std::array<size_t,3>>();
    sample.barycentric=json.at("barycentric");sample.fraction=json.at("fraction");
}

template <class Json>
void to_json(Json& json, const EnvObject& obj)
{
    json["name"] = obj.name;
    json["fitness"] = obj.s_FitnessFunction;
    json["fitting"] = obj.s_FittingFunction;
    json["snake"] = *obj.snakeParameters;
    json["material"] = obj.material;
    json["geometry"] = obj.implicitShape;
    json["height-from"] = obj.heightFrom;
    json["min-score"] = obj.minScore;
    json["growth"] = {{"duration", obj.growthDuration}, {"initial-maturity", obj.initialMaturity}, {"response", obj.s_GrowthFunction}};
    json["optimize-position"] = obj.optimizePosition;
    json["spacing-group"] = obj.spacingGroup;
    json["minimum-spacing"] = obj.minimumSpacing;
    json["habitat-depth"] = obj.habitatDepth;
    json["deposition-rate"] = obj.materialDepositionRate;
    json["absorption-rate"] = obj.materialAbsorptionRate;
    json["on-death-deposition"] = obj.materialDepositionOnDeath;
    json["height"] = obj.height;
}


template <class Json>
void to_json(Json& json, const EnvPoint& obj)
{
    to_json(json, static_cast<const EnvObject&>(obj));
    json["flow-effect"] = obj.mainKelvinlets;
    json["radius"] = obj.radius;
    json["type"] = "Point";
}


template <class Json>
void to_json(Json& json, const EnvCurve& obj)
{
    to_json(json, static_cast<const EnvObject&>(obj));
    json["flow-effect"] = nlohmann::json({
        {"starting-effect", obj.startingPointKelvinlets},
        {"ending-effect", obj.endingPointKelvinlets},
        {"curve-effect", obj.curveKelvinlets}
    });
    json["length"] = obj.length;
    json["width"] = obj.width;
    json["type"] = "Curve";
    json["follows"] = obj.curveFollow == EnvCurve::SKELETON ? "skeleton" : obj.curveFollow == EnvCurve::ISOVALUE ? "isovalue" : "gradients";
    json["minimum-length"] = obj.minimumLength;
    json["minimum-support"] = obj.minimumSupport;
}


template <class Json>
void to_json(Json& json, const EnvArea& obj)
{
    to_json(json, static_cast<const EnvObject&>(obj));
    json["flow-effect"] = nlohmann::json({
        {"curve-effect", obj.curveKelvinlets},
        {"flow-attenuation", obj.flowAttenuation}
    });
    json["length"] = obj.length;
    json["width"] = obj.width;
    json["type"] = "Area";
    const auto mode=obj.effectiveEvaluationMode();
    json["evaluation-mode"] = mode==EnvArea::INTERIOR?"interior":mode==EnvArea::COMBINED?"combined":"boundary";
    json["evaluation-spacing"] = obj.evaluationSpacing;
    json["interior-weight"] = obj.interiorWeight;
    json["minimum-area"] = obj.minimumArea;
    json["minimum-support"] = obj.minimumSupport;
}


template <class Json>
void to_json(Json& json, const EnvObjectInstance& obj)
{
    json["name"] = obj.getDefinition()->name;
    json["age"] = obj.age;
    json["maturity"] = obj.maturity;
    json["spawn-time"] = obj.spawnTime;
    json["manual"] = obj.createdManually;
    json["fitness-at-creation"] = obj.fitnessScoreAtCreation;
    json["orientation"] = obj.storedOrientation;
    json["id"] = obj.ID;
}


template <class Json>
void to_json(Json& json, const EnvPointInstance& obj)
{
    to_json(json, static_cast<const EnvObjectInstance&>(obj));
    json["position"] = obj.position;
}


template <class Json>
void to_json(Json& json, const EnvCurveInstance& obj)
{
    to_json(json, static_cast<const EnvObjectInstance&>(obj));
    json["curve"] = obj.curve;
}


template <class Json>
void to_json(Json& json, const EnvAreaInstance& obj)
{
    to_json(json, static_cast<const EnvObjectInstance&>(obj));
    json["curve"] = Polyline(*obj.curve.curve);
    json["curve"]["closed"] = true; // Curve-to-Polyline conversion does not copy closure.
    json["pending-iterations"] = obj.pendingIterations;
    if(obj.quadrature.valid)json["region-quadrature"]={{"vertices",obj.quadrature.vertices},{"reference-vertices",obj.quadrature.referenceVertices},
        {"triangles",obj.quadrature.triangles},{"interior",obj.quadrature.interior},{"boundary",obj.quadrature.boundary},{"spacing",obj.quadrature.spacing}};
}

template <class Json>
void to_json(Json& json, const EnvMaterial& material)
{
    json["name"] = material.name;
    // json["data"] = material.currentState;
    json["decay"] = material.decay;
    json["diffusion-speed"] = material.diffusionSpeed;
    json["mass"] = material.mass;
    json["water-transport"] = material.waterTransport;
    json["virtual-height"] = material.virtualHeight;
}



template <class Json>
void to_json(Json&json, const DepositionRate &depos)
{
    json["radius"] = depos.radius;
    json["rate"] = depos.rate;
    json["kernel"] = depos.kernel.profile==MaterialKernel::Gaussian?"gaussian":"uniform";
    json["kernel-width"] = depos.kernel.width;
}


template <class Json>
void to_json(Json&json, const AbsorptionRate &absorb)
{
    json["radius"] = absorb.radius;
    json["rate"] = absorb.rate;
    json["kernel"] = absorb.kernel.profile==MaterialKernel::Gaussian?"gaussian":"uniform";
    json["kernel-width"] = absorb.kernel.width;
}


template <class Json>
void to_json(Json&json, const EnvObject::HeightmapFrom &heightfrom)
{
    if (heightfrom == EnvObject::SURFACE) { json = "Surface"; return; }
    if (heightfrom == EnvObject::WATER) { json = "Water"; return; }
    if (heightfrom == EnvObject::GROUND) { json = "Ground"; return; }
}



template <class Json>
void to_json(Json&json, const ImplicitPatch::PredefinedShapes& predefinedShape)
{
    json = stringFromPredefinedShape(predefinedShape);
}



template <class Json>
void to_json(Json&json, const TerrainTypes& material)
{
    json = stringFromMaterial(material);
}






template <class Json>
void from_json(const Json& json, EnvObject& obj)
{
    std::map<std::string, DepositionRate> materialDepositionRate;
    std::map<std::string, AbsorptionRate> materialAbsorptionRate;
    std::map<std::string, DepositionRate> materialDepositionOnDeath;

    if (json.contains("deposition-rate")) {
        auto deposits = json.at("deposition-rate").template get<std::map<std::string, DepositionRate>>();
        for (auto& [mat, val] : deposits) {
            materialDepositionRate[mat] = val;
        }
    }
    if (json.contains("absorption-rate")) {
        auto absorbs = json.at("absorption-rate").template get<std::map<std::string, AbsorptionRate>>();
        for (auto& [mat, val] : absorbs) {
            materialAbsorptionRate[mat] = val;
        }
    }
    if (json.contains("on-death-deposition")) {
        auto depos = json.at("on-death-deposition").template get<std::map<std::string, DepositionRate>>();
        for (auto& [mat, val] : depos) {
            materialDepositionOnDeath[mat] = val;
        }
    }


    obj.name = toLower(json.at("name"));
    obj.materialAbsorptionRate = materialAbsorptionRate;
    obj.materialDepositionRate = materialDepositionRate;
    obj.materialDepositionOnDeath = materialDepositionOnDeath;
    if (json.contains("rule"))
        obj.s_FitnessFunction = json.at("rule");
    else
        obj.s_FitnessFunction = json.at("fitness");

    if (json.contains("fitting")) {
        obj.s_FittingFunction = json.at("fitting");
    } else {
        obj.s_FittingFunction = "";
    }
    // if (json.contains("snake"))
        // obj.snakeParameters = json.at("snake");
    obj.snakeParameters = new SnakeSegmentationParameters;
    from_json(json.at("snake"), *obj.snakeParameters);

    obj.material = json.at("material");
    obj.implicitShape = json.at("geometry");
    obj.heightFrom = json.value("height-from", EnvObject::SURFACE);
    obj.minScore = json.at("min-score");
    const auto growth = json.value("growth", Json::object());
    obj.growthDuration = growth.value("duration", 0.f);
    obj.initialMaturity = growth.value("initial-maturity", .1f);
    obj.s_GrowthFunction = growth.value("response", std::string());
    if (!std::isfinite(obj.growthDuration) || obj.growthDuration < 0.f ||
        !std::isfinite(obj.initialMaturity) || obj.initialMaturity < 0.f || obj.initialMaturity > 1.f)
        throw std::invalid_argument("Growth requires nonnegative finite duration and initial-maturity in [0,1]");
    obj.optimizePosition = json.value("optimize-position", true);
    obj.habitatDepth = toLower(json.value("habitat-depth", std::string("surface")));
    if (obj.habitatDepth != "surface" && obj.habitatDepth != "substrate")
        throw std::invalid_argument("Unknown habitat-depth policy: " + obj.habitatDepth);
    obj.spacingGroup = json.value("spacing-group", std::string());
    obj.minimumSpacing = json.value("minimum-spacing", 0.f);
    if (!std::isfinite(obj.minimumSpacing) || obj.minimumSpacing < 0)
        throw std::invalid_argument("minimum-spacing must be finite and nonnegative");
    obj.height = json.at("height");
}

template <class Json>
void from_json(const Json& json, EnvPoint& obj)
{
    from_json(json, static_cast<EnvObject&>(obj));
    obj.radius = json.at("radius");
    if (json.contains("flow-effect")) {
        obj.mainKelvinlets = json.at("flow-effect");
    }
}

template <class Json>
void from_json(const Json& json, EnvCurve& obj)
{
    from_json(json, static_cast<EnvObject&>(obj));

    obj.width = json.at("width");
    obj.length = json.at("length");
    const std::string follows = json.value("follows", std::string("gradients"));
    if (follows == "skeleton") obj.curveFollow = EnvCurve::SKELETON;
    else if (follows == "isovalue") obj.curveFollow = EnvCurve::ISOVALUE;
    else if (follows == "gradients") obj.curveFollow = EnvCurve::GRADIENTS;
    else throw std::invalid_argument("Unknown curve following mode: " + follows);
    obj.minimumLength = json.value("minimum-length", 0.f);
    obj.minimumSupport = json.value("minimum-support", 0.f);
    if (!std::isfinite(obj.minimumLength) || obj.minimumLength < 0 || !std::isfinite(obj.minimumSupport) || obj.minimumSupport < 0 || obj.minimumSupport > 1)
        throw std::invalid_argument("Invalid curve support constraints");
    if (json.contains("flow-effect")) {
        auto flow = json.at("flow-effect");
        obj.startingPointKelvinlets = flow.at("starting-effect");
        obj.endingPointKelvinlets = flow.at("ending-effect");
        std::vector<Kelvinlet*> curveKelvinlets = flow.at("curve-effect");
        for (auto& k : curveKelvinlets) {
            obj.curveKelvinlets.push_back((dynamic_cast<KelvinletPoint*>(k))->cloneToCurveKelvinlet());
        }
        // obj.curveKelvinlets = flow.at("curve-effect");
    }

    // obj.recomputeEvaluationPoints();
}

template <class Json>
void from_json(const Json& json, EnvArea& obj)
{
    from_json(json, static_cast<EnvObject&>(obj));

    obj.width = json.at("width");
    obj.length = json.at("length");
    const auto mode=toLower(json.value("evaluation-mode",json.value("evaluate-inside",false)?std::string("interior"):std::string("boundary")));
    if(mode=="boundary")obj.evaluationMode=EnvArea::BOUNDARY;
    else if(mode=="interior")obj.evaluationMode=EnvArea::INTERIOR;
    else if(mode=="combined")obj.evaluationMode=EnvArea::COMBINED;
    else throw std::invalid_argument("Unknown region evaluation mode: "+mode);
    obj.evaluateInside=false; // Legacy writes are an alias; explicit modes own persisted policy.
    obj.evaluationSpacing=json.value("evaluation-spacing",1.f);
    obj.interiorWeight=json.value("interior-weight",.5f);
    obj.minimumArea=json.value("minimum-area",0.f);
    obj.minimumSupport=json.value("minimum-support",0.f);
    if(!std::isfinite(obj.width)||obj.width<=0 || !std::isfinite(obj.length)||obj.length<=0 ||
       !std::isfinite(obj.evaluationSpacing)||obj.evaluationSpacing<=0 ||
       !std::isfinite(obj.interiorWeight)||obj.interiorWeight<0 || obj.interiorWeight>1 ||
       !std::isfinite(obj.minimumArea)||obj.minimumArea<0 ||
       !std::isfinite(obj.minimumSupport)||obj.minimumSupport<0 || obj.minimumSupport>1)
        throw std::invalid_argument("Invalid region dimensions, integration or support settings");
    // obj.snake = ContinuousAreaOptimizer::getSnakeForAreaOptimizedShape(obj.fittingFunction, obj.width * obj.length);

    if (json.contains("flow-effect")) {
        auto flow = json.at("flow-effect");
        std::vector<Kelvinlet*> curveKelvinlets = flow.at("curve-effect");
        for (auto& k : curveKelvinlets) {
            obj.curveKelvinlets.push_back((dynamic_cast<KelvinletPoint*>(k))->cloneToCurveKelvinlet());
        }
        obj.flowAttenuation = flow.at("flow-attenuation");
    }

    // obj.recomputeEvaluationPoints();
}





template <class Json>
void from_json(const Json& json, EnvObjectInstance& obj, EnvironmentalScene*& scene)
{
    obj.ID = json.at("id");
    obj.age = json.value("age", 0.f);
    obj.maturity = json.value("maturity", 1.f); // legacy saved objects were adults
    obj.spawnTime = json.value("spawn-time", scene->currentTime - obj.age);
    if (!std::isfinite(obj.age) || obj.age < 0 || !std::isfinite(obj.maturity) || obj.maturity < 0 || obj.maturity > 1 || !std::isfinite(obj.spawnTime))
        throw std::invalid_argument("Invalid saved environmental object growth state");
    obj.createdManually = json.at("manual");
    obj.fitnessScoreAtCreation = json.value("fitness-at-creation", json.value("fitnessScoreAtCreation", -1.f));
    obj.storedOrientation = json.value("orientation", Vector3::invalid);
    obj.scene = scene;
    obj.definition = obj.scene->availableObjects[json.at("name")];
}

template <class Json>
void from_json(const Json& json, EnvPointInstance& obj, EnvironmentalScene*& scene)
{
    from_json(json, static_cast<EnvObjectInstance&>(obj), scene);
    obj.position = json.at("position");
    obj.recomputeEvaluationPoints();
}

template <class Json>
void from_json(const Json& json, EnvCurveInstance& obj, EnvironmentalScene*& scene)
{
    from_json(json, static_cast<EnvObjectInstance&>(obj), scene);
    obj.curve = json.at("curve");
    obj.recomputeEvaluationPoints();
}

template <class Json>
void from_json(const Json& json, EnvAreaInstance& obj, EnvironmentalScene*& scene)
{
    from_json(json, static_cast<EnvObjectInstance&>(obj), scene);
    std::unique_ptr<Curve> loaded(make_curve_from_json(json.at("curve")));
    if(!obj.updateCurve(Contour(*loaded)))throw std::invalid_argument("Invalid saved region boundary");
    obj.pendingIterations=json.value("pending-iterations",0.f);
    if(!std::isfinite(obj.pendingIterations)||obj.pendingIterations<0 || obj.pendingIterations>1000)
        throw std::invalid_argument("Invalid saved region relaxation work");
    if(json.contains("region-quadrature")) {
        const auto& saved=json.at("region-quadrature");
        RegionQuadrature q;q.vertices=saved.at("vertices").template get<std::vector<Vector3>>();
        q.referenceVertices=saved.at("reference-vertices").template get<std::vector<Vector3>>();
        q.triangles=saved.at("triangles").template get<std::vector<std::array<size_t,3>>>();
        q.interior=saved.at("interior").template get<std::vector<RegionQuadrature::Sample>>();
        q.boundary=saved.at("boundary").template get<std::vector<RegionQuadrature::Sample>>();
        q.spacing=saved.at("spacing");
        const auto points=obj.curve.curve->getPath();bool same=points.size()==q.vertices.size();
        if(same)for(size_t i=0;i<points.size();++i)if(points[i].x()!=q.vertices[i].x() || points[i].y()!=q.vertices[i].y() || points[i].z()!=q.vertices[i].z()){same=false;break;}
        if(!same || !q.restore())throw std::invalid_argument("Invalid saved region integration cage");
        if(q.spacing==obj.getDefinition()->evaluationSpacing)obj.quadrature=std::move(q);
    }
    obj.recomputeEvaluationPoints();
}




template <class Json>
void from_json(const Json& json, EnvMaterial& material)
{
    material.name = json.at("name");
    // material.currentState = json.at("data");
    material.decay = json.at("decay");
    material.diffusionSpeed = json.at("diffusion-speed");
    material.mass = json.at("mass");
    material.waterTransport = json.at("water-transport");
    material.virtualHeight = json.at("virtual-height");
}

template <class Json>
void from_json(const Json &json, DepositionRate &depos)
{
    depos.radius = json.at("radius");
    depos.rate = json.at("rate");
    const auto profile=toLower(json.value("kernel",std::string("uniform")));
    if(profile=="uniform")depos.kernel.profile=MaterialKernel::Uniform;
    else if(profile=="gaussian")depos.kernel.profile=MaterialKernel::Gaussian;
    else throw std::invalid_argument("Unknown material kernel: "+profile);
    depos.kernel.width=json.value("kernel-width",.5f);
    depos.kernel.validate(depos.radius,depos.rate);
    if(depos.rate<0)throw std::invalid_argument("Authored material exchange rates must be nonnegative");
}

template <class Json>
void from_json(const Json &json, AbsorptionRate &absorb)
{
    absorb.radius = json.at("radius");
    absorb.rate = json.at("rate");
    const auto profile=toLower(json.value("kernel",std::string("uniform")));
    if(profile=="uniform")absorb.kernel.profile=MaterialKernel::Uniform;
    else if(profile=="gaussian")absorb.kernel.profile=MaterialKernel::Gaussian;
    else throw std::invalid_argument("Unknown material kernel: "+profile);
    absorb.kernel.width=json.value("kernel-width",.5f);
    absorb.kernel.validate(absorb.radius,absorb.rate);
    if(absorb.rate<0)throw std::invalid_argument("Authored material exchange rates must be nonnegative");
}

template <class Json>
void from_json(const Json &json, EnvObject::HeightmapFrom &heightfrom)
{
    const std::string identifier = toLower(json);
    if (identifier == "surface") { heightfrom = EnvObject::SURFACE; return; }
    if (identifier == "water") { heightfrom = EnvObject::WATER; return; }
    if (identifier == "ground") { heightfrom = EnvObject::GROUND; return; }
    throw std::invalid_argument("Unknown height-from mode: " + identifier);
}


template <class Json>
void from_json(const Json &json, ImplicitPatch::PredefinedShapes& predefinedShape)
{
    predefinedShape = predefinedShapeFromString(json);
}


template <class Json>
void from_json(const Json &json, TerrainTypes& material)
{
    material = materialFromString(json);
}
















template <class Json>
void to_json(Json& json, const EnvObject* envObj)
{
    if (auto obj = dynamic_cast<const EnvPoint*>(envObj))
        to_json(json, *obj);
    if (auto obj = dynamic_cast<const EnvCurve*>(envObj))
        to_json(json, *obj);
    if (auto obj = dynamic_cast<const EnvArea*>(envObj))
        to_json(json, *obj);
}


template <class Json>
EnvObject* make_envobj_from_json(const Json& json)
{
    const std::string type = toLower(json.at("type"));

    if (type == "point")  return new EnvPoint();
    if (type == "curve") return new EnvCurve();
    if (type == "area") return new EnvArea();

    throw std::runtime_error("Unknown Environmental Object type: " + type);
}


template <class Json>
void from_json(const Json& json, EnvObject*& envObject)
{
    envObject = make_envobj_from_json(json);
    from_json(json, *envObject);
}








template <class Json>
void to_json(Json& json, const EnvObjectInstance* envObj)
{
    if (auto obj = dynamic_cast<const EnvPointInstance*>(envObj))
        to_json(json, *obj);
    if (auto obj = dynamic_cast<const EnvCurveInstance*>(envObj))
        to_json(json, *obj);
    if (auto obj = dynamic_cast<const EnvAreaInstance*>(envObj))
        to_json(json, *obj);
}


template <class Json>
EnvObjectInstance* make_envobj_instance_from_json(const Json& json, EnvironmentalScene*& scene)
{
    auto* instance=scene->instantiate(json.at("name"));
    if(!instance)throw std::invalid_argument("Saved environmental object has no active definition");
    return instance;
}


template <class Json>
void from_json(const Json& json, EnvObjectInstance*& envObject, EnvironmentalScene*& scene)
{
    envObject = make_envobj_instance_from_json(json, scene);
    try {
        if(auto* point=dynamic_cast<EnvPointInstance*>(envObject))from_json(json,*point,scene);
        else if(auto* curve=dynamic_cast<EnvCurveInstance*>(envObject))from_json(json,*curve,scene);
        else if(auto* area=dynamic_cast<EnvAreaInstance*>(envObject))from_json(json,*area,scene);
    } catch(...) {scene->removeObject(envObject);delete envObject;envObject=nullptr;throw;}
}


#endif // ENVOBJSERIALIZER_H
