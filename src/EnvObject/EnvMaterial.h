#ifndef ENVMATERIAL_H
#define ENVMATERIAL_H

#include "DataStructure/Matrix3.h"

class EnvMaterial
{
public:
    EnvMaterial();
    EnvMaterial(const std::string& name, float diffusionSpeed, float waterTransport, float mass, float decay, float virtualHeight, const Vector3& gridSize);

    std::string name;
    float diffusionSpeed = 0.f;
    float waterTransport = 0.f;
    float mass = 0.f;
    float decay = 1.f;
    float virtualHeight = 1.f;

    bool isStable = false;

    GridF currentState;

    struct RelaxationReport {
        int iterations = 0;
        float residual = 0.f; // maximum projected stationary rate residual
        float tolerance = 0.f;
        float pseudoTimeStep = 0.f;
        bool converged = false;
    } relaxation;

    // Unit grid spacing, no-flux diffusion and open advective boundaries
    // (free outflow, zero exterior inflow). Source and uptake
    // are frozen signed rates; uptake is limited by local availability.
    // decay is retention per unit pseudo-time: loss coefficient = -log(decay).
    // diffusionSpeed is now a deterministic diffusion coefficient in grid units.
    void relax(const GridV3& waterCurrents, const GridV3& heightsGradients,
               const GridF& netSource, int maxIterations = 1024,
               float absoluteTolerance = 1e-6f, float relativeTolerance = 1e-5f,
               float maximumPseudoTimeStep = 1.f);

    // One transport/loss relaxation iteration; dt bounds numerical pseudo-time.
    // Scene evolution uses relax(), independently of scene dt.
    void update(const GridV3& waterCurrents, const GridV3& heightsGradients, float dt);
};

#endif // ENVMATERIAL_H
