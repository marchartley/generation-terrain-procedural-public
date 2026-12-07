#ifndef ENVAREA_H
#define ENVAREA_H

class EnvArea;
class EnvAreaInstance;

#include "EnvObject/EnvObject.h"

class EnvArea : public EnvObject {
public:
    EnvArea();

    virtual EnvObjectInstance* instantiate();
    virtual EnvArea* clone() const;

    float width = 1.f;
    float length = 1.f;
    float flowAttenuation = 0.f;

    std::vector<KelvinletCurve*> curveKelvinlets;

    enum EvaluationMode { BOUNDARY, INTERIOR, COMBINED };
    EvaluationMode evaluationMode = BOUNDARY;
    bool evaluateInside = false; // Legacy C++ alias; JSON uses evaluation-mode.
    EvaluationMode effectiveEvaluationMode() const { return evaluationMode==BOUNDARY && evaluateInside ? INTERIOR : evaluationMode; }
    float evaluationSpacing = 1.f;
    float interiorWeight = .5f; // combined mode: normalized area/boundary mixture
    float minimumSupport = 0.f;
    float minimumArea = 0.f;


    virtual bool isArea() const { return true; }

    virtual void clearKelvinlets();
};


class EnvAreaInstance : public EnvObjectInstance {
public:
    EnvAreaInstance();
    EnvAreaInstance(EnvArea* definition);
    virtual ~EnvAreaInstance() {}

    EnvArea* getDefinition() const { return dynamic_cast<EnvArea*>(definition); }

    Contour curve;
    SnakeImageFieldExplicit fittingField;
    SnakeSegmentationParameters relaxationParameters;
    float pendingIterations = 0.f;
    RegionQuadrature quadrature;
    size_t samplingGeneration = 0;
    Vector3 evaluationCenter; // area centroid, independent of contour vertex density
    void prepareSnake();
    void bindSnake();
    double fittingObjective(const Curve& candidate) const;
    bool validRegion(const std::vector<Vector3>& vertices) const;
    using EnvObjectInstance::evaluate;
    float evaluate() override;
    SurvivalReport survivalReport() override;

    virtual float getSqrDistance(const Vector3& position);
    virtual std::map<std::string, Vector3> getAllProperties(const Vector3& position) const;
    virtual EnvAreaInstance* clone();
    // static EnvAreaInstance* instantiate(const std::string& objectName);

    virtual bool placeInTerrain(const Vector3& seedPosition);
    virtual bool placeInTerrain(const Curve& seedCurve);
    virtual bool placeInTerrain(const Contour& seedCurve);

    virtual void improvePositionning(float steps);

    virtual void recomputeEvaluationPoints();

    virtual void applyDeposition(EnvMaterial& material);
    virtual void applyAbsorption(EnvMaterial& material);
    virtual void applyDepositionOnDeath();

    bool hasFlowModifiers() const override { return !getDefinition()->curveKelvinlets.empty(); }
    virtual GridV3& computeFlowModification(GridV3& waterFlow, float scale = 1.f);
    virtual ImplicitPatch* createImplicitPatch(const GridF& heights, ImplicitPrimitive *previousPrimitive = nullptr);
    // virtual GridF createHeightfield();

    virtual EnvAreaInstance& translate(const Vector3& translation);
    bool updateCurve(const Contour& newContour);
};

#endif // ENVAREA_H
