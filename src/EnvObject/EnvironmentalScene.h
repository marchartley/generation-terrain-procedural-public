#ifndef ENVIRONMENTALSCENE_H
#define ENVIRONMENTALSCENE_H

class EnvironmentalScene;

#include "EnvObject/EnvObject.h"
#include "EnvObject/EnvPoint.h"
#include "EnvObject/EnvCurve.h"
#include "EnvObject/EnvArea.h"
#include "EnvObject/EnvScenario.h"
#include "EnvObject/EnvMaterial.h"
#include "FluidSimulation/WarpedFluidSimulation.h"

// typedef GraphTemplate<EnvObject*> GraphObj;
// typedef GraphNodeTemplate<EnvObject*> GraphNodeObj;

typedef std::pair<std::map<std::string, float>, std::map<std::string, float>> MaterialsTransformation;

class EnvironmentalScene
{
public:
    EnvironmentalScene();

    GridV3 &initFlow(bool force = false);

    nlohmann::ordered_json readEnvObjectsFile(const std::string& filename);
    nlohmann::ordered_json readEnvObjectsFileContent(const std::string& content);
    void updateEnvObjectsFileContent(const std::string& filename);

    nlohmann::ordered_json readEnvMaterialsFile(const std::string& filename);
    nlohmann::ordered_json readEnvMaterialsFileContent(const std::string& content);
    void updateEnvMaterialsFileContent(const std::string& filename);

    void readEnvMaterialsTransformationsFile(const std::string& filename);
    void readEnvMaterialsTransformationsFileContent(const std::string& content);
    void updateEnvMaterialsTransformationFileContent(const std::string& filename);

    nlohmann::ordered_json readScenarioFile(const std::string& filename);
    nlohmann::ordered_json readScenarioFileContent(const std::string& content);
    void updateScenarioFileContent(const std::string& filename);

    std::vector<std::string> getMaterialsToUpdate() const;


    GridV3 flowfield;
    GridV3 initialFlowfield;

    std::map<std::string, EnvMaterial> materials;

    std::map<std::string, EnvObject*> availableObjects;
    std::vector<EnvObjectInstance*> instantiatedObjects;

    EnvObjectInstance* findClosest(const std::string& objectName, const Vector3& pos);

    bool canPlacePoint(const EnvObject& definition, const Vector3& position,
                       const EnvObjectInstance* ignore = nullptr) const;
    void optimizeObjectPositions(float step, bool refreshObjectProperties = true);
    EnvObjectInstance* instantiate(const std::string& objectName);
    void removeObject(EnvObjectInstance *obj);
    void removeAllObjects();
    // bool applyEffects(const GridF& heights, const GridV3 &userFlow = GridV3());
    // bool updateSedimentation(const GridF& heights);
    EnvMaterial& stabilizeOneMaterial(const GridV3& heightsGradients, const GridV3& smoothFluids, EnvMaterial& material, int maxIterations = 1024);
    // std::vector<std::string> updateAllMaterialsOnce(const GridV3& heightsGradients, const GridV3& smoothFluids, const std::vector<std::string>& unstableMaterials);
    void stabilizeMaterials(const GridF& heights, int maxIterations = 1024); // Inspect each material.relaxation for convergence/cap.
    void applyMaterialsTransformations();
    void setFlowInputs(const GridV3& userFlow = GridV3(), const GridV3& simulationFlow = GridV3());
    bool hasOwnCurrentContribution(const EnvObjectInstance* observer) const;
    Vector3 currentAt(const Vector3& position, const EnvObjectInstance* observer = nullptr, bool interpolate = true) const;
    Vector3 currentGradientAt(const Vector3& position, const EnvObjectInstance* observer, bool interpolate = true) const;
    const GridV3& updateFlowfield(const GridV3& userFlow = GridV3(), const GridV3& simulationFlow = GridV3());
    void advanceTime(float dt);
    // Supply the composed current terrain before material relaxation/publication.
    // Raw flowfield assignments remain prescribed fields; setFlowInputs enables assembly.
    void updateTerrainFlow(const GridF& surface, float waterElevation);
    bool terrainFlowEnabled = true;
    const GridV3& terrainFlowCorrection() const { return terrainFlowDelta; }
    const TerrainFlowResult& terrainFlowReport() const { return cachedTerrainFlow; }

    int currentMaxID;

    std::map<std::string, GridV3> allVectorProperties;
    std::map<std::string, GridF> allScalarProperties;
    void precomputeTerrainProperties(const GridF &heightmap, float waterLevel, float maxHeight);
    void recomputeTerrainPropertiesForObject(const std::string& objectName, bool refreshPresence = true);
    void recomputeFlowAndSandProperties(const GridF &heightmap, float waterLevel, float maxHeight);
    void recomputeFlow();
    void recomputeHabitatProperties(const GridF& substrate, const GridF& surface, float waterLevel, float maxHeight);
    const GridF* depthField(const EnvObject* definition) const;
    void rebuildPresenceFields();
    void rebuildPresenceField(const std::string& type);
    float presenceAt(const std::string& type, const Vector3& position,
                     const EnvObjectInstance* observer = nullptr, bool interpolate = true) const;
    void prepareHabitatStep(const GridF& initialHeightmap, float waterLevel, float maxHeight, float dt, float flowErosionFactor = 0.f, bool displayGrooves = false);
    std::vector<std::pair<EnvObjectInstance*, SurvivalReport>> mortalityCandidates();
    GridF habitatSubstrate, habitatSurface;
    size_t habitatRevision = 0;

    GridF getHeightmap(const GridF &initialHeightmap, float absoluteWaterLevel, float flowErosionFactor = 0.f, bool displayGrooves = false);

    void reset();

    // GraphObj sceneToGraph();

    std::vector<MaterialsTransformation> transformationRules;

    float currentTime;
    float absoluteWaterLevel = 0.f; // Updated with the habitat snapshot, in terrain units.

    Scenario scenario;
private:
    struct FlowContribution {
        int id;
        std::shared_ptr<const GridV3> delta;
    };
    std::map<const EnvObjectInstance*, FlowContribution> appliedFlowContributions, publishedFlowContributions;
    GridV3 flowUserInput, flowSimulationInput, recordedFlowfield;
    bool flowAssemblyEnabled = false;
    const GridV3& assembleFlowfield(bool applyTerrain = true);
    GridF terrainFlowSurface, cachedTerrainSurface;
    float terrainFlowWaterLevel = 0, cachedTerrainWaterLevel = 0;
    GridV3 cachedTerrainAmbient, terrainFlowDelta;
    TerrainFlowResult cachedTerrainFlow;
    struct PresenceContribution {
        std::string type;
        int id;
        Vector3i origin;
        GridF samples;
    };
    std::map<const EnvObjectInstance*, PresenceContribution> presenceContributions;
    std::set<std::string> presenceTypes;
};

#endif // ENVIRONMENTALSCENE_H
