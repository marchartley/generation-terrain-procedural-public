#ifndef WARPEDFLUIDSIMULATION_H
#define WARPEDFLUIDSIMULATION_H

#include "FluidSimulation.h"

// Depth-averaged, unit-grid quasi-steady projection of a supplied current.
// Face discharge is conservative; cell velocities are a reconstruction for the
// environmental grid. This is not a transient or viscous fluid simulation.
struct TerrainFlowResult {
    GridV3 velocities;
    GridF depth;
    GridV3 faceDischarge; // positive X/Y faces, including right/top domain edges
    int iterations = 0;
    double residual = 0, tolerance = 0, boundaryFlux = 0;
    bool converged = false;
};

class WarpedFluidSimulation : public FluidSimulation
{
public:
    WarpedFluidSimulation();
    WarpedFluidSimulation(int x, int y, int z);

    virtual void step();
    virtual void handleCollisions();

    virtual GridV3 getVelocities(int newSizeX, int newSizeY, int newSizeZ);
    virtual Vector3 getVelocity(int x, int y, int z);
    virtual void addVelocity(int x, int y, int z, const Vector3& amount);

    Vector3 mainDirection = Vector3(1, 0, 0);

    GridV3 velocities;
    void addObstacles(const GridF &obstacles);
    void setObstacles(const GridF &obstacles);

    void recomputeVelocities();

    static TerrainFlowResult terrainResponse(const GridF& surface, float waterLevel,
                                             const GridV3& ambient, int maxIterations = 2048);
    // Dry cells and cell components normal to an adjacent dry cell are zero.
    static void constrainToWater(GridV3& current, const GridF& depth);
};

#endif // WARPEDFLUIDSIMULATION_H
