#ifndef ENVOBJECT_H
#define ENVOBJECT_H

#include "Curves/Contour.h"
#include "Utils/json.h"
#include "DataStructure/Matrix3.h"
#include "DataStructure/Vector3.h"

#include "TerrainGen/Heightmap.h"
#include "TerrainGen/LayerBasedGrid.h"
#include "TerrainGen/VoxelGrid.h"
#include "TerrainGen/ImplicitPatch.h"
#include "Graph/FastPoissonGraph.h"

#include "EnvMaterial.h"

#include "DataStructure/Kelvinlet.h"

#include "EnvObject/PositionOptimizer.h"
// #include "EnvObject/EnvScenario.h"

class EnvPoint;
class EnvCurve;
class EnvArea;

class EnvObject;


class EnvPointInstance;
class EnvCurveInstance;
class EnvAreaInstance;

class EnvObjectInstance;

struct SurvivalReport {
    bool alive = false;
    float score = 0, meanFitness = 0, threshold = 0;
    float supportedFraction = 1, length = 0, minimumLength = 0, minimumSupport = 0;
    float minimumDepth = 0, maximumDepth = 0, time = 0;
    float area = 0, minimumArea = 0;
    size_t habitatRevision = 0;
    std::string depthReference;
    std::vector<std::string> reasons;
    std::string describe() const;
};

class EnvironmentalScene;
// #include "EnvObject/EnvironmentalScene.h"


// Peak-normalized distance profile. Radius is the finite support cutoff;
// width is sigma/radius for the compact Gaussian (zero at the cutoff).
struct MaterialKernel {
    enum Profile { Uniform, Gaussian };
    Profile profile = Uniform;
    float width = .5f;
    double value(double squaredDistance, double radius) const;
    void validate(float radius, float rate) const;
};

struct DepositionRate {
    float radius = 0;
    float rate = 0;
    MaterialKernel kernel{};
};

struct AbsorptionRate {
    float radius = 0;
    float rate = 0;
    MaterialKernel kernel{};
};


struct EnvPointKelvinletAttachment {
    float relativeDistanceToCenter;
    float angleFromCurrents;
    KelvinletPoint* kelvinlet;
};

struct EnvObjectKelvinletAttachment {
    enum AnchorPoint { START, END, CURVE };

    AnchorPoint anchor;
    EnvPointKelvinletAttachment* kelvinletFromPoint;
    KelvinletCurve* kelvinletFromCurve;
};


class EnvObject
{
public:
    EnvObject();
    virtual ~EnvObject();
    static std::function<float(const Vector3&)> parseFittingFunction(std::string formula, std::string currentObject, EnvironmentalScene *scene, bool removeSelfInstances = false, EnvObjectInstance* myObject = nullptr, bool interpolateScalars = false);

    using ContextualFitness = std::function<float(const Vector3&, const EnvObjectInstance*)>;
    static ContextualFitness parseContextualFitness(std::string formula, std::string currentObject,
                                                    EnvironmentalScene* scene, bool removeSelfInstances = false, bool interpolateScalars = false);
    void compileFitnessFunction(EnvironmentalScene* scene);
    void compileFittingFunction(EnvironmentalScene* scene);

    float height = 1.f;

    void updateFittingFunction();


    std::string name;
    // Fitting guides relaxation; fitness controls recruitment and survival.
    std::string s_FittingFunction;
    std::function<float(const Vector3&)> fittingFunction;
    std::string s_FitnessFunction;
    std::function<float(const Vector3&)> fitnessFunction;
    // Loaded rules share one compiled expression; instance time is supplied at evaluation.
    ContextualFitness contextualFitnessFunction;
    ContextualFitness contextualFittingFunction;
    // Vector3 flowEffect;
    std::map<std::string, DepositionRate> materialDepositionRate;
    std::map<std::string, AbsorptionRate> materialAbsorptionRate;
    std::map<std::string, DepositionRate> materialDepositionOnDeath;
    float age = 0.f;
    std::map<std::string, float> needsForGrowth;
    std::map<std::string, float> currentSatisfaction;
    float fitnessScoreAtCreation = -1.f;
    std::vector<Vector3> evaluationPositions;
    // Zero duration preserves catalogs that predate continuous growth.
    float growthDuration = 0.f;
    float initialMaturity = .1f;
    std::string s_GrowthFunction;
    ContextualFitness contextualGrowthFunction;
    float minScore = 0.f;
    bool optimizePosition = true; // Legacy catalogs retain explicit relaxation.
    std::string spacingGroup; // Empty means this definition's name (point placement only).
    float minimumSpacing = 0.f;
    std::string habitatDepth = "surface"; // surface or substrate; shared by all object objectives.

    TerrainTypes material = SAND;
    ImplicitPatch::PredefinedShapes implicitShape = ImplicitPatch::None;

    SnakeSegmentationParameters* snakeParameters;
    SnakeImageFieldImplicit* snakeField;

    virtual EnvObjectInstance* instantiate() = 0;


    virtual bool isPoint() const { return false; }
    virtual bool isCurve() const { return false; }
    virtual bool isArea() const { return false; }

    virtual EnvObject* clone() const = 0;

    virtual void clearKelvinlets() = 0;


    enum HeightmapFrom {
        SURFACE, GROUND, WATER
    };
    HeightmapFrom heightFrom = SURFACE;



    EnvironmentalScene* scene = nullptr;

    /*

    int ID = -1;
    float spawnTime = 0.f;

    SnakeSegmentation snake;
    // bool snakeDefined = false;





    virtual float getSqrDistance(const Vector3& position) = 0;
    virtual std::map<std::string, Vector3> getAllProperties(const Vector3& position) const = 0;

    virtual void recomputeEvaluationPoints() = 0;

    virtual EnvObject* clone() = 0;
    virtual float computeGrowingState();
    virtual float computeGrowingState2();
    virtual void applyDeposition(EnvMaterial& material) = 0;
    virtual void applyAbsorption(EnvMaterial& material) = 0;
    virtual void applyDepositionOnDeath() = 0;
    virtual GridV3& computeFlowModification(GridV3& waterFlow) = 0;
    virtual ImplicitPatch* createImplicitPatch(const GridF& height, ImplicitPrimitive *previousPrimitive = nullptr) = 0;
    virtual GridF createHeightfield();
    virtual EnvObject& translate(const Vector3& translation) = 0;
    float evaluate(const Vector3& position);
    virtual float evaluate();

    virtual bool placeInTerrain(const Vector3& seedPosition) = 0;
    virtual bool placeInTerrain(const BSpline& seedCurve) = 0;

    virtual void improvePositionning(float stepsOrDistance) = 0;

    void die();

    bool premature = false;

    bool createdManually = false;
    bool geometryNeedsUpdate = true;

    enum HeightmapFrom {
        SURFACE, GROUND, WATER
    };
    HeightmapFrom heightFrom = SURFACE;

    GridV3 _cachedFlowModif;
    ImplicitPatch* _patch = nullptr;
    GridF _cachedHeightfield;

    GridF _cachedAbsorptionDepositionField;

    Vector3 storedOrientation = Vector3::invalid;



    EnvironmentalScene* scene = nullptr;
    */
};




class EnvObjectInstance
{
public:
    EnvObjectInstance();
    EnvObjectInstance(EnvObject *definition);
    virtual ~EnvObjectInstance() {}

    float age = 0.f;
    float maturity = 1.f;
    float fitnessScoreAtCreation = -1.f;
    std::vector<Vector3> evaluationPositions;
    std::vector<float> evaluationWeights; // Empty means equal weights (point/legacy samples).
    int ID = -1;
    float spawnTime = 0.f;

    EnvObject* definition;

    virtual EnvObject* getDefinition() const { return dynamic_cast<EnvObject*>(definition); }

    SnakeSegmentation snake; //

    virtual float getSqrDistance(const Vector3& position) = 0;
    virtual std::map<std::string, Vector3> getAllProperties(const Vector3& position) const = 0;

    virtual void recomputeEvaluationPoints() = 0;

    virtual EnvObjectInstance* clone() = 0;
    virtual float computeGrowingState();
    float growthRate();
    // Shared XY skeleton-distance rasterization, signed uptake left for the solver.
    void applyMaterialExchange(EnvMaterial& material, float radius, float rate, const MaterialKernel& kernel) const;
    void advanceGrowth(float dt, float rate);
    ImplicitPatch* createEmptyGrowthPatch(ImplicitPrimitive* previousPrimitive);
    virtual float computeGrowingState2();
    virtual void applyDeposition(EnvMaterial& material) = 0;
    virtual void applyAbsorption(EnvMaterial& material) = 0;
    virtual void applyDepositionOnDeath() = 0;
    virtual bool hasFlowModifiers() const { return true; }
    virtual GridV3& computeFlowModification(GridV3& waterFlow, float scale = 1.f) = 0;
    virtual ImplicitPatch* createImplicitPatch(const GridF& height, ImplicitPrimitive *previousPrimitive = nullptr) = 0;
    virtual GridF createHeightfield();
    virtual EnvObjectInstance& translate(const Vector3& translation) = 0;
    float evaluate(const Vector3& position);
    float evaluateFitting(const Vector3& position);
    virtual float evaluate();
    virtual SurvivalReport survivalReport();
    SurvivalReport makeSurvivalReport(float meanFitness);

    virtual bool placeInTerrain(const Vector3& seedPosition) = 0;
    virtual bool placeInTerrain(const Curve& seedCurve) = 0;

    virtual void improvePositionning(float stepsOrDistance) = 0;

    void die();

    bool premature = false;

    bool createdManually = false;
    bool geometryNeedsUpdate = true;

    GridV3 _cachedFlowModif;
    ImplicitPatch* _patch = nullptr;
    GridF _cachedHeightfield;

    GridF _cachedAbsorptionDepositionField;

    Vector3 storedOrientation = Vector3::invalid;

    EnvironmentalScene* scene = nullptr;
};

#endif // ENVOBJECT_H
