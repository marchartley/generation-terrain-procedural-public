#include "EnvironmentalScene.h"


#include "serialization/Serializer.h"


EnvironmentalScene::EnvironmentalScene()
{
    initFlow();
    this->materials = std::map<std::string, EnvMaterial>();
    this->availableObjects = std::map<std::string, EnvObject*>();
    this->instantiatedObjects = std::vector<EnvObjectInstance*>();
    this->currentMaxID = -1;
    this->transformationRules = std::vector<MaterialsTransformation>();
    this->currentTime = 0;
    this->scenario = Scenario(this);

    this->allVectorProperties = std::map<std::string, GridV3>();
    this->allScalarProperties = std::map<std::string, GridF>();
}

GridV3& EnvironmentalScene::initFlow(bool force) {
    if (force || this->flowfield.empty()) {
        this->initialFlowfield = GridV3(100, 100, 1, Vector3(0, 0, 0));
        this->initialFlowfield.raiseErrorOnBadCoord = false;
        this->initialFlowfield.returned_value_on_outside = RETURN_VALUE_ON_OUTSIDE::REPEAT_VALUE;
        this->flowfield = this->initialFlowfield;
        appliedFlowContributions.clear();
        publishedFlowContributions.clear();
        recordedFlowfield.clear();
        flowUserInput.clear();
        flowSimulationInput.clear();
        flowAssemblyEnabled = false;
        terrainFlowSurface.clear(); cachedTerrainSurface.clear();
        cachedTerrainAmbient.clear(); terrainFlowDelta.clear();
        cachedTerrainFlow = {};
    }
    return this->flowfield;
}

nlohmann::ordered_json EnvironmentalScene::readEnvObjectsFile(const std::string& filename)
{
    std::ifstream file(filename);
    std::string content((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    return this->readEnvObjectsFileContent(content);
}

nlohmann::ordered_json EnvironmentalScene::readEnvObjectsFileContent(const std::string& content)
{
    auto json = nlohmann::ordered_json::parse(toLower(content));
    for (auto& obj : json) {
        std::string objName = toLower(obj["name"]);
        if (startsWith(objName, "--")) continue; // Ignore some objects if the name starts with "--"
        std::cout << "Reading '" << objName << "'" << std::endl;
        if (!obj.contains("type")) {
            throw std::domain_error("No type given for Environmental Object defined as " + nlohmann::to_string(obj));
        }

        if (obj["type"] == "point") {
            EnvPoint o = obj.get<EnvPoint>();
            this->availableObjects[objName] = o.clone();
        } else if (obj["type"] == "curve") {
            EnvCurve o = obj.get<EnvCurve>();
            this->availableObjects[objName] = o.clone();
        } else if (obj["type"] == "area") {
            EnvArea o = obj.get<EnvArea>();
            this->availableObjects[objName] = o.clone();
        } else {
            throw std::domain_error("Unrecognized type for Environmental Object defined as " + nlohmann::to_string(obj));
        }
    }


    for (auto& [name, obj] : this->availableObjects) {
        std::cout << "Defining rules for " << name << std::endl;
        obj->scene = this;
        obj->compileFittingFunction(this);
        obj->compileFitnessFunction(this);
        obj->contextualGrowthFunction = obj->s_GrowthFunction.empty() ? EnvObject::ContextualFitness{} :
            EnvObject::parseContextualFitness(obj->s_GrowthFunction, name, this, false, true);
        obj->updateFittingFunction();
    }

    for (auto& obj : this->instantiatedObjects) {
        auto name = obj->getDefinition()->name;
        auto* definition = this->availableObjects.at(name);
        if (obj->getDefinition()->isPoint() == definition->isPoint() &&
            obj->getDefinition()->isCurve() == definition->isCurve() &&
            obj->getDefinition()->isArea() == definition->isArea()) {
            // Existing instances must use reloaded formulas and footprint dimensions too.
            obj->definition = definition;
            obj->snake.params = definition->snakeParameters;
            obj->snake.field = definition->snakeField;
            obj->geometryNeedsUpdate = true;
            obj->_cachedHeightfield.clear();
            obj->_cachedFlowModif.clear();
            obj->_cachedAbsorptionDepositionField.clear();
            if(auto* area=dynamic_cast<EnvAreaInstance*>(obj)){
                area->relaxationParameters=*definition->snakeParameters;
                area->recomputeEvaluationPoints();
            }
        }
    }
    rebuildPresenceFields();
    return json;
}

void EnvironmentalScene::updateEnvObjectsFileContent(const std::string &filename)
{
    std::vector<EnvObject*> allObjects;
    for (const auto& [name, obj] : this->availableObjects)
        allObjects.push_back(obj);

    nlohmann::ordered_json envObjectsJSON = allObjects;

    std::ofstream outObjs = std::ofstream(filename, std::ios_base::out | std::ios_base::trunc);
    outObjs << envObjectsJSON.dump(1, '\t');
    outObjs.close();
}

nlohmann::ordered_json EnvironmentalScene::readEnvMaterialsFile(const std::string& filename)
{
    std::ifstream file(filename);
    std::string content((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    return this->readEnvMaterialsFileContent(content);
}

nlohmann::ordered_json EnvironmentalScene::readEnvMaterialsFileContent(const std::string& content)
{
    auto json = nlohmann::ordered_json::parse(toLower(content));
    for (auto& mat : json) {
        std::string matName = mat["name"];
        if (startsWith(matName, "--")) continue;
        EnvMaterial material = mat;

        if (this->materials.count(matName) != 0) {
            material.currentState = this->materials[matName].currentState;
        } else {
            material.currentState = GridF(this->flowfield.getDimensions(), 0.f);
        }

        this->materials[matName] = material;
    }
    return json;
}

void EnvironmentalScene::updateEnvMaterialsFileContent(const std::string &filename)
{
    std::vector<EnvMaterial> allMaterials;

    for (const auto [name, mat] : this->materials)
        allMaterials.push_back(mat);

    nlohmann::ordered_json materialsJSON = allMaterials;

    std::ofstream out = std::ofstream(filename, std::ios_base::out | std::ios_base::trunc);
    out << materialsJSON.dump(1, '\t');
    out.close();
}

void EnvironmentalScene::readEnvMaterialsTransformationsFile(const std::string& filename)
{
    std::ifstream file(filename);
    std::string content((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    this->readEnvMaterialsTransformationsFileContent(content);
}

void EnvironmentalScene::readEnvMaterialsTransformationsFileContent(const std::string& content)
{
    std::vector<MaterialsTransformation> rules;
    //    std::string sline;
    auto lines = split(content, "\n");
    //    while (std::getline(content, sline)) {
    for (const std::string& sline : lines) {
        if (sline.empty() || sline[0] == '#') continue; // Comments with "#"
        std::istringstream line(sline);
        std::map<std::string, float> inputs, outputs;
        std::string value, word, operation;
        bool transformationValid = true;
        // Get inputs
        while (operation != "=") {
            line >> value;
            line >> word;
            line >> operation;
            inputs[word] = std::stof(value);
            transformationValid &= (this->materials.count(word) != 0);
        }
        // Get outputs
        while (true) {
            line >> value;
            line >> word;
            outputs[word] = std::stof(value);
            transformationValid &= (this->materials.count(word) != 0);
            if (!(line >> operation)) break;
        }
        if (transformationValid)
            rules.push_back({inputs, outputs});
        else {
            std::cerr << "Transformation not valid : " << sline << std::endl;
        }
    }
    this->transformationRules = rules;
}

void EnvironmentalScene::updateEnvMaterialsTransformationFileContent(const std::string &filename)
{
    // TODO
    throw std::logic_error("EnvironmentalScene::updateEnvMaterialsTransformationFileContent() not implemented yet.");
}

nlohmann::ordered_json EnvironmentalScene::readScenarioFile(const std::string& filename)
{
    std::ifstream file(filename);
    std::string content((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    return this->readScenarioFileContent(content);
}

nlohmann::ordered_json EnvironmentalScene::readScenarioFileContent(const std::string& content)
{
    auto json = nlohmann::ordered_json::parse(toLower(content));

    scenario = Scenario(this);

    auto objects = json.at("objects");
    // auto objects = objects_json.get<std::map<std::string, nlohmann::json>>();
    for (const auto& [name, obj] : objects.items()) {
        float proba = obj["proba"];
        int amount = (obj.contains("amount") ? obj["amount"].get<int>() : -1);

        scenario.addObject(name, proba, amount);
    }

    auto events = json["events"];
    for (auto& event : events) {
        std::string type = toLower(event["type"]);
        float startTime = event["start"];
        float endTime = event["end"];

        if (type == "waterlevel") {
            float amount = event["amount"];
            scenario.waterLevelEvents.push_back(WaterLevelEvent(amount, startTime, endTime));
        } else if (type == "storm") {
            Vector3 position = event["position"];
            Vector3 direction = event["direction"];
            float sigma = event["sigma"];
            scenario.stormEvents.push_back(StormEvent(position, direction, sigma, startTime, endTime));
        } else if (type == "subsidence") {
            Vector3 position = event["position"];
            float amount = event["amount"];
            float sigma = event["sigma"];
            scenario.subsidenceEvents.push_back(SubsidenceEvent(position, amount, sigma, startTime, endTime));
        } else if (type == "tectonic") {
            Vector3 direction = event["direction"];
            float sigma = event["sigma"];
            scenario.tectonicEvents.push_back(TectonicEvent(direction, sigma, startTime, endTime));
        } else {
            std::cerr << "The event " << type << " is not recognized..." << std::endl;
        }
    }

    auto parameters = json["simulation"];
    float duration = parameters["end"];
    float dt = parameters["dt"];
    float waterLevel = parameters["waterlevel"];

    scenario.duration = duration;
    scenario.dt = dt;
    scenario.waterLevel = waterLevel;

    return json;
}

void EnvironmentalScene::updateScenarioFileContent(const std::string &filename)
{
    // TODO
    throw std::logic_error("EnvironmentalScene::updateScenarioFileContent() not implemented yet.");
}

std::vector<std::string> EnvironmentalScene::getMaterialsToUpdate() const
{
    std::vector<std::string> names;
    // Residual larvae, shade and sediment must keep evolving after their last
    // source dies, otherwise extinct communities leave permanent ghost fields.
    for (const auto& [name, material] : materials) {
        if (std::any_of(material.currentState.begin(), material.currentState.end(),
                        [](float value) { return value != 0.f; })) names.push_back(name);
    }

    for (size_t i = 0; i < this->instantiatedObjects.size(); i++) {
        auto& object = this->instantiatedObjects[i];
        for (auto& [materialName, absorb] : object->getDefinition()->materialAbsorptionRate) {
            if (absorb.rate > 0 && std::find(names.begin(), names.end(), materialName) == names.end()) {
                names.push_back(materialName);
            }
        }
        for (auto& [materialName, depos] : object->getDefinition()->materialDepositionRate) {
            if (depos.rate > 0 && std::find(names.begin(), names.end(), materialName) == names.end()) {
                names.push_back(materialName);
            }
        }
    }
    return names;
}


EnvObjectInstance *EnvironmentalScene::findClosest(const std::string& objectName, const Vector3& pos)
{
    float minDist = std::numeric_limits<float>::max();
    EnvObjectInstance* bestElem = nullptr;
    for (auto& instance : this->instantiatedObjects) {
        if (instance->getDefinition()->name != objectName) continue;
        float distance = instance->getSqrDistance(pos);
        if (distance < minDist) {
            minDist = distance;
            bestElem = instance;
        }
    }
    return bestElem;
}


bool EnvironmentalScene::canPlacePoint(const EnvObject& definition, const Vector3& position,
                                       const EnvObjectInstance* ignore) const
{
    const auto group = definition.spacingGroup.empty() ? definition.name : definition.spacingGroup;
    for (const auto* instance : instantiatedObjects) {
        if (instance == ignore || !instance->getDefinition()->isPoint()) continue;
        const auto* other = instance->getDefinition();
        const auto otherGroup = other->spacingGroup.empty() ? other->name : other->spacingGroup;
        if (group != otherGroup) continue;
        const float spacing = std::max(definition.minimumSpacing, other->minimumSpacing);
        if (spacing > 0 && (position.xy() - static_cast<const EnvPointInstance*>(instance)->position.xy()).norm2() < spacing * spacing)
            return false;
    }
    return true;
}

void EnvironmentalScene::optimizeObjectPositions(float step, bool refreshObjectProperties)
{
    std::set<std::string> changed;
    // Use the same cached environmental fields for every object's relaxation.
    for (auto* object : instantiatedObjects) {
        if (!object->getDefinition()->optimizePosition || object->createdManually) continue;
        object->improvePositionning(step);
        changed.insert(object->getDefinition()->name);
    }
    if (refreshObjectProperties) for (const auto& name : changed) recomputeTerrainPropertiesForObject(name);
}

EnvObjectInstance* EnvironmentalScene::instantiate(const std::string& objectName)
{
    if (this->availableObjects.count(objectName) == 0) {
        return nullptr;
    }
    this->currentMaxID++;
    this->availableObjects[objectName]->scene = this;
    auto object = this->availableObjects[objectName]->instantiate();
    object->ID = this->currentMaxID;
    object->scene = this;
    object->spawnTime = currentTime;
    this->instantiatedObjects.push_back(object);
    return object;
}

void EnvironmentalScene::removeObject(EnvObjectInstance *obj)
{
    if (obj) {
        auto& list = this->instantiatedObjects;
        auto found = std::find(list.begin(), list.end(), obj);
        if (found != list.end()) list.erase(found);
    }
}

void EnvironmentalScene::removeAllObjects()
{
    for (auto& object : this->instantiatedObjects) {
        delete object;
    }
    this->instantiatedObjects.clear();
    rebuildPresenceFields();
    appliedFlowContributions.clear();
    publishedFlowContributions.clear();
    if (flowAssemblyEnabled) { assembleFlowfield(); recomputeFlow(); }
    else recordedFlowfield.clear();
}

EnvMaterial& EnvironmentalScene::stabilizeOneMaterial(const GridV3& heightsGradients, const GridV3& smoothFluids, EnvMaterial& material, int maxIterations)
{
    // Assemble rates on a zero field, independently of the warm-start stock.
    // All object effects and external fields stay frozen throughout this solve.
    EnvMaterial rates = material;
    rates.currentState = GridF(material.currentState.getDimensions());
    for (auto* object : instantiatedObjects) object->applyDeposition(rates);
    for (auto* object : instantiatedObjects) object->applyAbsorption(rates);
    material.relax(smoothFluids, heightsGradients, rates.currentState, maxIterations);
    return material;
}

void EnvironmentalScene::stabilizeMaterials(const GridF &heights, int maxIterations)
{
    GridV3 heightsGradients = heights.gradient();
    // auto smoothFluids = this->flowfield.meanSmooth(3, 3, 1, true);
    std::vector<std::string> unstableMaterials = this->getMaterialsToUpdate();

    // Exceptions must leave the OpenMP region on their originating thread.
    std::vector<std::exception_ptr> failures(unstableMaterials.size());
    #pragma omp parallel for schedule(dynamic)
    for (size_t i = 0; i < unstableMaterials.size(); i++) {
        try {
            this->stabilizeOneMaterial(heightsGradients, this->flowfield, this->materials.at(unstableMaterials[i]), maxIterations);
        } catch (...) {
            failures[i] = std::current_exception();
        }
    }
    for (const auto& failure : failures)
        if (failure) std::rethrow_exception(failure);
}

void EnvironmentalScene::applyMaterialsTransformations()
{
    displayProcessTime("Filling compact materials... ", [&]() {
            std::set<std::string> neededMaterials;
            for (size_t iRule = 0; iRule < transformationRules.size(); iRule++) {
                auto [input, output] = transformationRules[iRule];
                for (const auto& [inMaterial, inDose] : input) {
                    neededMaterials.insert(inMaterial);
                }
                for (const auto& [outMaterial, outDose] : output) {
                    neededMaterials.insert(outMaterial);
                }
            }
            std::map<std::string, float> initialState; // Loop the map creation only once
            for (const auto& matName : neededMaterials)
                initialState.insert({matName, 0.f});
            Matrix3<std::map<std::string, float>> allMaterials(this->flowfield.getDimensions(), initialState);
            allMaterials.iterateParallel([&] (size_t i) {
                for (const auto& [matName, amount] : allMaterials[i]) {
                    allMaterials[i][matName] = this->materials[matName].currentState[i];
                }

                for (size_t iRule = 0; iRule < transformationRules.size(); iRule++) {
                    const auto& [input, output] = transformationRules[iRule];
                    float maxTransform = 10000.f;
                    for (const auto& [inMaterial, inDose] : input) {
                        float inAmount = allMaterials[i][inMaterial];
                        float transformVal = inAmount / inDose;
                        maxTransform = std::min(maxTransform, transformVal);
                    }
                    if (maxTransform > 1e-3) {
                        for (const auto& [inMaterial, inDose] : input) {
                            allMaterials[i][inMaterial] -= inDose * maxTransform;
                        }
                        for (const auto& [outMaterial, outDose] : output) {
                            allMaterials[i][outMaterial] += outDose * maxTransform;
                        }
                    }
                }
            });

            for (auto& matName : neededMaterials) {
                auto& mat = this->materials[matName];
                mat.currentState.iterateParallel([&](size_t i) {
                    mat.currentState[i] = allMaterials[i][matName];
                });
            }
        }, false);
}

void EnvironmentalScene::setFlowInputs(const GridV3& userFlow, const GridV3& simulationFlow)
{
    flowUserInput = userFlow;
    flowSimulationInput = simulationFlow;
    flowAssemblyEnabled = true;
}

const GridV3& EnvironmentalScene::updateFlowfield(const GridV3& userFlow, const GridV3& simulationFlow)
{
    setFlowInputs(userFlow, simulationFlow);
    return assembleFlowfield();
}

void EnvironmentalScene::updateTerrainFlow(const GridF& surface, float waterElevation)
{
    if (surface.getDimensions() != flowfield.getDimensions() || !std::isfinite(waterElevation))
        throw std::invalid_argument("Invalid terrain flow surface or water elevation");
    terrainFlowSurface = surface;
    terrainFlowWaterLevel = waterElevation;
    if (flowAssemblyEnabled) assembleFlowfield();
}

const GridV3& EnvironmentalScene::assembleFlowfield(bool applyTerrain)
{
    flowfield = scenario.computeStorm(initialFlowfield.getDimensions());
    if (!flowUserInput.empty()) flowfield += flowUserInput;
    if (!flowSimulationInput.empty()) flowfield += flowSimulationInput;
    const bool useTerrain = applyTerrain && terrainFlowEnabled && !terrainFlowSurface.empty();
    terrainFlowDelta = GridV3(flowfield.getDimensions());
    if (useTerrain) {
        const bool sameSurface = terrainFlowSurface.getDimensions() == cachedTerrainSurface.getDimensions() &&
            std::equal(terrainFlowSurface.begin(), terrainFlowSurface.end(), cachedTerrainSurface.begin());
        // Vec3 equality is approximate; even small forcing edits must invalidate.
        const bool sameAmbient = flowfield.getDimensions() == cachedTerrainAmbient.getDimensions() &&
            std::equal(flowfield.begin(), flowfield.end(), cachedTerrainAmbient.begin(), [](const Vector3& a, const Vector3& b) {
                return a.x() == b.x() && a.y() == b.y() && a.z() == b.z();
            });
        if (!sameSurface || !sameAmbient || terrainFlowWaterLevel != cachedTerrainWaterLevel) {
            cachedTerrainFlow = WarpedFluidSimulation::terrainResponse(terrainFlowSurface, terrainFlowWaterLevel, flowfield);
            cachedTerrainSurface = terrainFlowSurface;
            cachedTerrainAmbient = flowfield;
            cachedTerrainWaterLevel = terrainFlowWaterLevel;
        }
        terrainFlowDelta = cachedTerrainFlow.velocities - flowfield;
        flowfield = cachedTerrainFlow.velocities;
    }
    appliedFlowContributions.clear();
    for (auto* object : instantiatedObjects) {
        const float maturity = object->computeGrowingState();
        if (!object->hasFlowModifiers() || maturity <= 0.f) continue;
        GridV3 delta = flowfield;
        object->computeFlowModification(flowfield);
        if (useTerrain) WarpedFluidSimulation::constrainToWater(flowfield, cachedTerrainFlow.depth);
        bool nonzero = false;
        delta.iterate([&](size_t i) {
            const Vector3 previous = delta[i];
            delta[i] = (flowfield[i] - previous) * maturity;
            flowfield[i] = previous + delta[i];
            nonzero = nonzero || delta[i].x() != 0 || delta[i].y() != 0 || delta[i].z() != 0;
        });
        if (nonzero) appliedFlowContributions.insert_or_assign(object,
            FlowContribution{object->ID, std::make_shared<const GridV3>(std::move(delta))});
    }
    recordedFlowfield = flowfield;
    return flowfield;
}

void EnvironmentalScene::advanceTime(float dt)
{
    if (!std::isfinite(dt) || dt <= 0.f || !std::isfinite(currentTime + dt) || currentTime + dt <= currentTime)
        throw std::invalid_argument("Environmental simulation time step must be finite and positive");
    // All growth responses see the same previously published habitat and time.
    // They are evaluated before changing any actor's state.
    std::vector<float> rates;
    rates.reserve(instantiatedObjects.size());
    for (auto* obj : instantiatedObjects) rates.push_back(obj->growthRate());
    for (size_t i = 0; i < instantiatedObjects.size(); ++i) {
        instantiatedObjects[i]->age += dt;
        instantiatedObjects[i]->advanceGrowth(dt, rates[i]);
    }
    currentTime += dt;
}


void EnvironmentalScene::precomputeTerrainProperties(const GridF& heightmap, float waterLevel, float maxHeight)
{

    displayProcessTime("Computing terrain properties... ", [&]() {
        Vector3 terrainDimensions = heightmap.getDimensions();
        GridF initialScalarPropertyMap(terrainDimensions, 0.f);
        GridV3 initialVectorPropertyMap(terrainDimensions, Vector3::invalid);

        // Initialize the maps
        for (auto& [name, obj] : this->availableObjects) {
            this->allVectorProperties[name] = initialVectorPropertyMap;
            this->allVectorProperties[name + ".center"] = initialVectorPropertyMap;
            this->allVectorProperties[name + ".start"] = initialVectorPropertyMap;
            this->allVectorProperties[name + ".end"] = initialVectorPropertyMap;
            this->allVectorProperties[name + ".normal"] = initialVectorPropertyMap;
            this->allVectorProperties[name + ".dir"] = initialVectorPropertyMap;
            this->allScalarProperties[name + ".inside"] = initialScalarPropertyMap;
            this->allScalarProperties[name + ".curvature"] = initialScalarPropertyMap;
        }
        this->allVectorProperties["current"] = initialVectorPropertyMap;
        this->allVectorProperties["current.dir"] = initialVectorPropertyMap;
        this->allScalarProperties["current.vel"] = initialScalarPropertyMap;
        this->allVectorProperties["current.gradient"] = initialVectorPropertyMap;

        this->allScalarProperties["depth"] = initialScalarPropertyMap;
        this->allVectorProperties["depth.gradient"] = initialVectorPropertyMap;

        this->allScalarProperties["fracture"] = initialScalarPropertyMap;
        this->allVectorProperties["fracture.gradient"] = initialVectorPropertyMap;

        for (const auto& [matName, material] : this->materials) {
            this->allScalarProperties[matName] = initialScalarPropertyMap;
            this->allVectorProperties[matName + ".gradient"] = initialVectorPropertyMap;
        }


        // Evaluate at each point
        for (const auto& [name, obj] : this->availableObjects) {
            displayProcessTime("Computing properties for " + name + "... ", [=]() {
                    this->recomputeTerrainPropertiesForObject(name, false);
                }, false);
        }
        updateTerrainFlow(heightmap, waterLevel*maxHeight);
        this->recomputeFlowAndSandProperties(heightmap, waterLevel, maxHeight);
    });
}

void EnvironmentalScene::recomputeTerrainPropertiesForObject(const std::string& objectName, bool refreshPresence)
{
    auto name = objectName;
    this->flowfield.iterateParallel([&](const Vector3i& pos) {
        //        auto [distance, object] = this->getSqrDistanceTo(name, pos);
        EnvObjectInstance* object = this->findClosest(objectName, pos);
        if (object == nullptr) {
            this->allVectorProperties[name](pos) = Vector3::invalid;
            this->allVectorProperties[name + ".center"](pos) = Vector3::invalid;
            this->allVectorProperties[name + ".start"](pos) = Vector3::invalid;
            this->allVectorProperties[name + ".end"](pos) = Vector3::invalid;
            this->allScalarProperties[name + ".inside"](pos) = 0.f;
            this->allVectorProperties[name + ".normal"](pos) = Vector3::invalid;
            this->allVectorProperties[name + ".dir"](pos) = Vector3::invalid;
            this->allScalarProperties[name + ".curvature"](pos) = 0.f;
        } else {
            auto allProperties = object->getAllProperties(pos);
            this->allVectorProperties[name](pos) = allProperties["default"];
            this->allVectorProperties[name + ".center"](pos) = allProperties["center"];
            this->allVectorProperties[name + ".start"](pos) = allProperties["start"];
            this->allVectorProperties[name + ".end"](pos) = allProperties["end"];
            this->allScalarProperties[name + ".inside"](pos) = (allProperties["inside"].isValid() ? 1.f : 0.f);
            this->allVectorProperties[name + ".normal"](pos) = allProperties["normal"];
            this->allVectorProperties[name + ".dir"](pos) = allProperties["dir"];
            this->allScalarProperties[name + ".curvature"](pos) = (allProperties["curvature"].x() < 1e5 ? allProperties["curvature"].x() : -1.f);
        }
    });
    if (refreshPresence) rebuildPresenceField(objectName);
}

void EnvironmentalScene::recomputeFlowAndSandProperties(const GridF& heightmap, float waterLevel, float maxHeight)
{
    recomputeHabitatProperties(heightmap, heightmap, waterLevel, maxHeight);
}

void EnvironmentalScene::recomputeHabitatProperties(const GridF& substrate, const GridF& surface, float waterLevel, float maxHeight)
{
    if (substrate.getDimensions() != surface.getDimensions()) throw std::invalid_argument("Habitat terrain dimensions differ");
    habitatSubstrate = substrate;
    habitatSurface = surface;
    rebuildPresenceFields();
    ++habitatRevision;
    absoluteWaterLevel = waterLevel * maxHeight;
    this->recomputeFlow();
    for (auto& [matName, material] : this->materials) {
        this->allScalarProperties[matName] = material.currentState;
        this->allVectorProperties[matName + ".gradient"] = material.currentState.gradient();
    }
    this->allScalarProperties["depth"] = ((waterLevel * maxHeight) - surface); //.meanSmooth(3, 3, 1));
    // this->allScalarProperties["depth"] = ((waterLevel * maxHeight) - heightmap.gaussianSmooth(1.f, true));
    this->allVectorProperties["depth.gradient"] = this->allScalarProperties["depth"].gradient();
    allScalarProperties["substrate.depth"] = absoluteWaterLevel - substrate;
    allScalarProperties["surface.depth"] = allScalarProperties["depth"];
    allVectorProperties["substrate.depth.gradient"] = allScalarProperties["substrate.depth"].gradient();
    allVectorProperties["surface.depth.gradient"] = allVectorProperties["depth.gradient"];

    this->allScalarProperties["fracture"] = this->scenario.computeTectonic(this->allScalarProperties["fracture"].getDimensions());
    this->allVectorProperties["fracture.gradient"] = this->allScalarProperties["fracture"].gradient();
}

void EnvironmentalScene::recomputeFlow()
{
    // Direct grid edits invalidate provenance; never subtract stale modifiers.
    bool same = recordedFlowfield.getDimensions() == flowfield.getDimensions();
    if (same) for (size_t i = 0; i < flowfield.size(); ++i) {
        const auto a = recordedFlowfield[i], b = flowfield[i];
        if (a.x() != b.x() || a.y() != b.y() || a.z() != b.z()) { same = false; break; }
    }
    if (!same) {
        appliedFlowContributions.clear();
        recordedFlowfield.clear();
        flowAssemblyEnabled = false;
    }
    publishedFlowContributions = appliedFlowContributions;
    allVectorProperties["current"] = flowfield;
    GridV3 direction(flowfield.getDimensions());
    GridF speed(flowfield.getDimensions());
    flowfield.iterateParallel([&](const Vector3i& pos) {
        const Vector3 value = flowfield(pos);
        direction(pos) = value.normalized();
        speed(pos) = value.norm();
    });
    allVectorProperties["current.dir"] = std::move(direction);
    allVectorProperties["current.gradient"] = speed.gradient();
    allScalarProperties["current.vel"] = std::move(speed);
}

GridF EnvironmentalScene::getHeightmap(const GridF& initialHeightmap, float absoluteWaterLevel, float flowErosionFactor, bool displayGrooves)
{
    GridF subsidedHeightmap = GridF(initialHeightmap.getDimensions());
    GridF subsidenceFactor = this->scenario.computeSubsidence(initialHeightmap.getDimensions());
    subsidedHeightmap = initialHeightmap * subsidenceFactor;

    GridF groundConstraintedHeights = GridF(subsidedHeightmap.getDimensions()); // Heightmaps from the ground
    GridF waterConstraintedHeights = GridF(subsidedHeightmap.getDimensions(), -100000.f); // Heightmaps from the water level
    GridF surfaceHeights = GridF(subsidedHeightmap.getDimensions());
    GridF waterCurveHeights(subsidedHeightmap.getDimensions(), -100000.f);
    for (auto& obj : this->instantiatedObjects) {
        if (auto patch = dynamic_cast<ImplicitPrimitive*>(obj->_patch)) {
            if (obj->getDefinition()->isCurve() && obj->getDefinition()->heightFrom == EnvObject::WATER &&
                obj->getDefinition()->implicitShape == ImplicitPatch::ParametricTunnel) {
                {
                    GridF tops(subsidedHeightmap.getDimensions(), -100000.f);
                    tops.paste(obj->createHeightfield(), patch->position.xy());
                    tops.iterate([&](size_t i) { tops[i] = std::min(tops[i], absoluteWaterLevel - 1.f); });
                    waterCurveHeights = GridF::max(waterCurveHeights, tops);
                }
                continue;
            }
            GridF grid = GridF(subsidedHeightmap.getDimensions(), 0.f);
            grid = grid.paste(obj->createHeightfield(), patch->position.xy());
            if (flowErosionFactor != 0 && this->materials.count(toLower(stringFromMaterial(obj->getDefinition()->material)))) {
                grid = grid.warpWith(this->flowfield * flowErosionFactor * this->materials[toLower(stringFromMaterial(obj->getDefinition()->material))].waterTransport, 10);
            }
            if (obj->getDefinition()->heightFrom == EnvObject::HeightmapFrom::SURFACE) {
                surfaceHeights = (surfaceHeights + grid * (isIn(obj->getDefinition()->material, LayerBasedGrid::invisibleLayers) ? -1.f : 1.f)).max(-15.f);
            } else if (obj->getDefinition()->heightFrom == EnvObject::HeightmapFrom::GROUND) {
                groundConstraintedHeights = groundConstraintedHeights.max(grid * subsidenceFactor, Vector3());
            } else if (obj->getDefinition()->heightFrom == EnvObject::HeightmapFrom::WATER) {
                grid.iterateParallel([&] (size_t i) {
                    grid[i] = (std::abs(grid[i]) < 1e-4 ? -10000.f : grid[i]);
                });
                // std::cout << "Max height for " << obj->name << ": " << grid.max() << " while height = " << obj->height << "(grow = " <<  obj->computeGrowingState2() << ")" << std::endl;
                waterConstraintedHeights = waterConstraintedHeights.max((grid - (obj->getDefinition()->height)) - (obj->getDefinition()->name == "lagoon" || obj->getDefinition()->name == "smalllagoon" ? 3.f : 1.f), Vector3()); // Not sure why I need to multiply by 2.0, but otherwise, maxHeight is heigher than obj->height...
            }
        }
    }
    // if (flowErosionFactor != 0) {
    // groundConstraintedHeights = groundConstraintedHeights.warpWith(this->flowfield * flowErosionFactor, 10);
    // waterConstraintedHeights = waterConstraintedHeights.warpWith(this->flowfield * flowErosionFactor, 10);
    // surfaceHeights = surfaceHeights.warpWith(this->flowfield * flowErosionFactor, 10);
    // }
    // Dirty, remove when you understand why lagoon get over the water...
    waterConstraintedHeights.iterateParallel([&](size_t i) {
        waterConstraintedHeights[i] = std::min(waterConstraintedHeights[i] + absoluteWaterLevel, absoluteWaterLevel - 1.f);
    });
    waterConstraintedHeights = waterConstraintedHeights.meanSmooth(3, 3, 1);
    // waterConstraintedHeights = waterConstraintedHeights.gaussianSmooth(1.f, true);

    bool modificationsAppliedToSurface = false;
    for (auto& obj : this->instantiatedObjects) {
        if (displayGrooves) {
            if (endsWith(toLower(obj->getDefinition()->name), "reef")) {
                auto objAsEnvCurve = dynamic_cast<EnvCurveInstance*>(obj);
                CatmullRomSpline path = objAsEnvCurve->curve;
                float nbGrooves = path.length() / 10.f;
                float sigma = objAsEnvCurve->getDefinition()->width;
                surfaceHeights.iterateParallel([&](const Vector3i& pos) {
                    float closestT = path.estimateClosestTime(pos);
                    float closestGrooveStartT = float(int(closestT * nbGrooves)) / nbGrooves;
                    auto [closestPoint, direction, normal] = path.pointAndDerivativeAndSecondDerivative(closestT);
                    auto closestGrooveStartPoint = path.getPoint(closestGrooveStartT);
                    if (direction.norm2() == 0) return;
                    direction.normalize();
                    auto fakeNormal = direction.rotated90XY(); // (normal.norm2() > 0 ? normal.normalize() : direction.rotated90XY());
                    Vector3 newSpace = Vector3(pos - closestGrooveStartPoint).changeBasis(direction, fakeNormal, Vector3(0, 0, 1)); //.rotated(Vector3(0, 0, random_gen::generate_perlin(closestT * 500.f) * 0.2f));
                    float sizeX = 1.f/(nbGrooves * .5f), sizeY = 1.f/(sigma * 1.f);
                    // float initialDistance = std::clamp(1.f - (pos - closestPoint).norm() / sigma, 0.f, 1.f);
                    float grooves = std::max(0.f, 1.f - (sizeX * std::abs(newSpace.x() - 1.f/sizeX) + std::pow(sizeY * newSpace.y(), 2.f)));
                    // return std::max(grooves, initialDistance);
                    const Vector3& flow = this->flowfield(pos);
                    const float relief = 2.f * grooves * std::max(abs(flow.dot(fakeNormal)), 0.f);
                    if (obj->getDefinition()->heightFrom == EnvObject::WATER)
                        waterCurveHeights(pos) = std::min(waterCurveHeights(pos) + relief, absoluteWaterLevel - 1.f);
                    else surfaceHeights(pos) += relief;
                });
                modificationsAppliedToSurface = true;
            }
        }
    }

    if (modificationsAppliedToSurface) {
        surfaceHeights = surfaceHeights.meanSmooth(3, 3, 1);
        // surfaceHeights = surfaceHeights.gaussianSmooth(1.f, true, true);
    }

    subsidedHeightmap = GridF::max(GridF::max(subsidedHeightmap, groundConstraintedHeights), waterConstraintedHeights);
    subsidedHeightmap = (subsidedHeightmap.max(-15.f) + surfaceHeights).max(-15.f);
    // subsidedHeightmap = GridF::max(GridF::max(subsidedHeightmap, groundConstraintedHeights), waterConstraintedHeights).meanSmooth(5, 5, 1);
    // subsidedHeightmap = (subsidedHeightmap.max(-15.f) + surfaceHeights).meanSmooth(3, 3, 1).max(-15.f);
    // subsidedHeightmap = GridF::max(GridF::max(subsidedHeightmap, groundConstraintedHeights), waterConstraintedHeights).gaussianSmooth(2.f, true, true);
    // subsidedHeightmap = (subsidedHeightmap.max(-15.f) + surfaceHeights).gaussianSmooth(1.f, true, true).max(-15.f);
    // Water-relative curves provide absolute tops, not additive tube thickness.
    // Preserve existing land and other objects; only the curve contribution is capped.
    subsidedHeightmap = GridF::max(subsidedHeightmap, waterCurveHeights);
    return subsidedHeightmap;
}

void EnvironmentalScene::reset()
{
    std::set<std::string> destroyedObjects;
    for (auto& obj : this->instantiatedObjects) {
        destroyedObjects.insert(obj->getDefinition()->name);
        delete obj;
    }
    this->instantiatedObjects.clear();
    for (const auto& name : destroyedObjects) {
        this->recomputeTerrainPropertiesForObject(name, false);
    }
    initFlow(true);
    recomputeFlow();
    for (auto& [matName, mat] : materials) {
        mat.currentState.reset();
    }

    rebuildPresenceFields();
}

const GridF* EnvironmentalScene::depthField(const EnvObject* definition) const
{
    const std::string key = definition && definition->habitatDepth == "substrate" ? "substrate.depth" : "depth";
    auto found = allScalarProperties.find(key);
    if (found == allScalarProperties.end()) found = allScalarProperties.find("depth");
    return found == allScalarProperties.end() || found->second.empty() ? nullptr : &found->second;
}

void EnvironmentalScene::prepareHabitatStep(const GridF& initialHeightmap, float waterLevel, float maxHeight, float dt, float flowErosionFactor, bool displayGrooves)
{
    // A synchronous step: effects/terrain/time are prepared once, then every
    // fitting and mortality decision sees this same published habitat.
    if (initialHeightmap.empty() || initialHeightmap.getDimensions() != flowfield.getDimensions() ||
        !std::isfinite(waterLevel) || !std::isfinite(maxHeight) || maxHeight <= 0)
        throw std::invalid_argument("Invalid habitat step terrain or water elevation");
    advanceTime(dt);
    scenario.dt = dt;
    if (flowAssemblyEnabled) assembleFlowfield(false);
    absoluteWaterLevel = waterLevel * maxHeight;
    const GridF substrate = initialHeightmap * scenario.computeSubsidence(initialHeightmap.getDimensions());
    for (auto* object : instantiatedObjects)
        object->createImplicitPatch(substrate, dynamic_cast<ImplicitPrimitive*>(object->_patch));
    const GridF surface = getHeightmap(initialHeightmap, absoluteWaterLevel, flowErosionFactor, displayGrooves);
    updateTerrainFlow(surface, absoluteWaterLevel);
    stabilizeMaterials(surface);
    for (const auto& [name, definition] : availableObjects) recomputeTerrainPropertiesForObject(name, false);
    recomputeHabitatProperties(substrate, surface, waterLevel, maxHeight);
    optimizeObjectPositions(dt, false);
}

std::vector<std::pair<EnvObjectInstance*, SurvivalReport>> EnvironmentalScene::mortalityCandidates()
{
    std::vector<std::pair<EnvObjectInstance*, SurvivalReport>> result;
    for (auto* object : instantiatedObjects) {
        auto report = object->survivalReport();
        if (!report.alive) result.emplace_back(object, std::move(report));
    }
    return result;
}

void EnvironmentalScene::rebuildPresenceFields()
{
    for (auto it = presenceTypes.begin(); it != presenceTypes.end();) {
        if (!availableObjects.count(*it)) {
            allScalarProperties.erase(*it + ".presence");
            it = presenceTypes.erase(it);
        } else ++it;
    }
    presenceContributions.clear();
    for (const auto& [type, definition] : availableObjects) rebuildPresenceField(type);
}

void EnvironmentalScene::rebuildPresenceField(const std::string& type)
{
    for (auto it = presenceContributions.begin(); it != presenceContributions.end();) {
        if (it->second.type == type) it = presenceContributions.erase(it);
        else ++it;
    }
    const std::string key = type + ".presence";
    if (!availableObjects.count(type)) {
        allScalarProperties.erase(key);
        presenceTypes.erase(type);
        return;
    }
    if (materials.count(key)) throw std::invalid_argument(key + " is reserved for automatic object presence");
    presenceTypes.insert(type);
    GridF total(flowfield.getDimensions());
    if (total.empty()) { allScalarProperties[key] = total; return; }
    for (const auto* object : instantiatedObjects) {
        if (object->getDefinition()->name != type || object->evaluationPositions.empty()) continue;
        Vector3 lower, upper;
        float radius = 0;
        std::function<float(const Vector3&)> distance2;
        if (const auto* point = dynamic_cast<const EnvPointInstance*>(object)) {
            if (!point->getDefinition() || !point->position.isValid()) continue;
            const Vector3 center = point->position.xy();
            radius = point->getDefinition()->radius;
            lower = upper = center;
            distance2 = [center](const Vector3& p) { return (p.xy()-center).norm2(); };
        } else if (const auto* curve = dynamic_cast<const EnvCurveInstance*>(object)) {
            if (!curve->getDefinition() || curve->curve.size() < 2) continue;
            Polyline path = curve->curve;
            for (auto& p : path) p.z() = 0;
            radius = curve->getDefinition()->width;
            lower = path.getAABBox().min(); upper = path.getAABBox().max();
            distance2 = [path](const Vector3& p) { return path.estimateSqrDistanceFrom(p.xy()); };
        } else if (const auto* area = dynamic_cast<const EnvAreaInstance*>(object)) {
            if (!area->getDefinition() || !area->curve.curve || area->curve.curve->size() < 3) continue;
            Contour contour(*area->curve.curve);
            for (auto& p : *contour.curve) p.z() = 0;
            radius = area->getDefinition()->width;
            lower = contour.curve->getAABBox().min(); upper = contour.curve->getAABBox().max();
            distance2 = [contour](const Vector3& p) {
                return contour.containsXY(p.xy(), false) ? 0.f : (p.xy()-contour.curve->estimateClosestPos(p.xy())).norm2();
            };
        } else continue;
        if (!std::isfinite(radius) || radius <= 0 || !lower.isValid() || !upper.isValid()) continue;
        // A smooth skirt beyond the existing body dimensions supplies a fitting gradient.
        // It is a soft influence radius, not a geometric exclusion/minimum spacing.
        const float support = radius*2;
        lower -= Vector3(support,support,0); upper += Vector3(support,support,0);
        if (upper.x() < 0 || upper.y() < 0 || lower.x() > total.sizeX-1 || lower.y() > total.sizeY-1) continue;
        const Vector3i origin(int(std::max(0.f,std::floor(lower.x()))), int(std::max(0.f,std::floor(lower.y()))),0);
        const int endX = int(std::min(float(total.sizeX-1),std::ceil(upper.x())));
        const int endY = int(std::min(float(total.sizeY-1),std::ceil(upper.y())));
        GridF samples(endX-origin.x()+1,endY-origin.y()+1,total.sizeZ);
        samples.iterateParallel([&](const Vector3i& p) {
            const float q = distance2(p+origin)/(support*support);
            samples(p) = q < 1 ? (1-std::max(0.f,q))*(1-std::max(0.f,q)) : 0.f;
        });
        samples.iterate([&](const Vector3i& p) { total(p+origin) += samples(p); });
        presenceContributions.insert_or_assign(object, PresenceContribution{type,object->ID,origin,std::move(samples)});
    }
    allScalarProperties[key] = std::move(total);
}

float EnvironmentalScene::presenceAt(const std::string& type, const Vector3& position,
                                     const EnvObjectInstance* observer, bool interpolate) const
{
    const auto total = allScalarProperties.find(type + ".presence");
    if (!position.isValid() || total == allScalarProperties.end() || total->second.empty()) return 0;
    float value = interpolate ? total->second.interpolate(position) : total->second(position);
    const auto own = presenceContributions.find(observer);
    if (observer && own != presenceContributions.end() && own->second.id == observer->ID && own->second.type == type) {
        const auto& contribution = own->second;
        const float self = interpolate ? contribution.samples.interpolate(position-contribution.origin)
                                       : contribution.samples(Vector3i(position)-contribution.origin);
        value -= self;
    }
    return std::max(0.f,value);
}

bool EnvironmentalScene::hasOwnCurrentContribution(const EnvObjectInstance* observer) const
{
    const auto found = publishedFlowContributions.find(observer);
    const auto full = allVectorProperties.find("current");
    return observer && found != publishedFlowContributions.end() && found->second.id == observer->ID &&
           full != allVectorProperties.end() && found->second.delta->getDimensions() == full->second.getDimensions();
}

Vector3 EnvironmentalScene::currentAt(const Vector3& position, const EnvObjectInstance* observer, bool interpolate) const
{
    const auto full = allVectorProperties.find("current");
    if (!position.isValid() || full == allVectorProperties.end() || full->second.empty()) return Vector3();
    Vector3 value = interpolate ? full->second.interpolate(position) : full->second(position);
    if (hasOwnCurrentContribution(observer)) {
        const auto& delta = *publishedFlowContributions.at(observer).delta;
        value -= interpolate ? delta.interpolate(position) : delta(position);
    }
    return value;
}

Vector3 EnvironmentalScene::currentGradientAt(const Vector3& position, const EnvObjectInstance* observer, bool interpolate) const
{
    const auto full = allVectorProperties.find("current");
    if (!position.isValid() || full == allVectorProperties.end() || full->second.empty()) return Vector3();
    const auto& grid = full->second;
    const Vector3 center = interpolate ? position : position.floor();
    const auto speed = [&](Vector3 p) {
        p.x() = std::clamp(p.x(), 0.f, float(grid.sizeX-1));
        p.y() = std::clamp(p.y(), 0.f, float(grid.sizeY-1));
        p.z() = std::clamp(p.z(), 0.f, float(grid.sizeZ-1));
        return currentAt(p, observer, interpolate).norm();
    };
    return Vector3((speed(center+Vector3(1,0,0))-speed(center-Vector3(1,0,0)))*.5f,
                   (speed(center+Vector3(0,1,0))-speed(center-Vector3(0,1,0)))*.5f,
                   grid.sizeZ > 1 ? (speed(center+Vector3(0,0,1))-speed(center-Vector3(0,0,1)))*.5f : 0.f);
}
