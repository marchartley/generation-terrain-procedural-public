#include "EnvMaterial.h"
#include <array>
#include <stdexcept>

EnvMaterial::EnvMaterial()
{

}

EnvMaterial::EnvMaterial(const std::string& name, float diffusionSpeed, float waterTransport, float mass, float decay, float virtualHeight, const Vector3 &gridSize)
    : name(name), diffusionSpeed(diffusionSpeed), waterTransport(waterTransport), mass(mass), decay(decay), virtualHeight(virtualHeight), currentState(GridF(gridSize))
{

}

void EnvMaterial::relax(const GridV3& waterCurrents, const GridV3& heightsGradients,
                        const GridF& netSource, int maxIterations,
                        float absoluteTolerance, float relativeTolerance,
                        float maximumPseudoTimeStep)
{
    relaxation = {};
    isStable = false;
    const auto dims = currentState.getDimensions();
    if (waterCurrents.getDimensions() != dims || heightsGradients.getDimensions() != dims ||
        netSource.getDimensions() != dims)
        throw std::invalid_argument("Material relaxation: incompatible field dimensions");
    if (!std::isfinite(decay) || decay < 0.f || decay > 1.f ||
        !std::isfinite(diffusionSpeed) || diffusionSpeed < 0.f ||
        !std::isfinite(waterTransport) || !std::isfinite(mass) ||
        !std::isfinite(maximumPseudoTimeStep) || maximumPseudoTimeStep <= 0.f ||
        !std::isfinite(absoluteTolerance) || absoluteTolerance <= 0.f ||
        !std::isfinite(relativeTolerance) || relativeTolerance < 0.f || maxIterations < 0)
        throw std::invalid_argument("Material relaxation: invalid coefficients or solver settings");

    // Finite-volume upwind advection and nearest-neighbor diffusion. Every
    // interior face has opposite fluxes in its two cells. Diffusion has zero
    // normal boundary flux; advection exits freely with zero exterior inflow.
    struct Cell {
        std::array<size_t, 6> neighbor{};
        std::array<float, 6> incoming{};
        float outgoing = 0.f;
        int count = 0;
    };
    std::vector<Cell> cells(currentState.size());
    const GridV3 velocity = waterCurrents * waterTransport - heightsGradients * mass;
    const float loss = decay > 0.f ? -std::log(decay) : 0.f;
    float maximumDiagonal = loss;
    float sourceScale = 0.f;
    for (size_t i = 0; i < currentState.size(); ++i) {
        if (!std::isfinite(currentState[i]) || !std::isfinite(netSource[i]) ||
            !std::isfinite(velocity[i].x()) || !std::isfinite(velocity[i].y()) || !std::isfinite(velocity[i].z()))
            throw std::invalid_argument("Material relaxation: non-finite field");
        currentState[i] = std::max(0.f, currentState[i]);
        sourceScale = std::max(sourceScale, std::abs(netSource[i]));
    }
    relaxation.tolerance = absoluteTolerance + relativeTolerance * sourceScale;
    // Retention zero is the limiting instantaneous-loss material, not log(0).
    if (decay == 0.f || currentState.empty()) {
        currentState = GridF(dims);
        relaxation.converged = isStable = true;
        return;
    }
    for (size_t i = 0; i < currentState.size(); ++i) {
        auto [x, y, z] = currentState.getCoord(i);
        auto& cell = cells[i];
        cell.outgoing = loss;
        auto face = [&](size_t j, float normalVelocity) {
            cell.neighbor[cell.count] = j;
            cell.incoming[cell.count++] = diffusionSpeed + std::max(-normalVelocity, 0.f);
            cell.outgoing += diffusionSpeed + std::max(normalVelocity, 0.f);
        };
        if (x > 0) face(currentState.getIndex(x-1,y,z), -(velocity[i].x()+velocity[currentState.getIndex(x-1,y,z)].x())*.5f);
        if (x+1 < currentState.sizeX) face(currentState.getIndex(x+1,y,z), (velocity[i].x()+velocity[currentState.getIndex(x+1,y,z)].x())*.5f);
        if (y > 0) face(currentState.getIndex(x,y-1,z), -(velocity[i].y()+velocity[currentState.getIndex(x,y-1,z)].y())*.5f);
        if (y+1 < currentState.sizeY) face(currentState.getIndex(x,y+1,z), (velocity[i].y()+velocity[currentState.getIndex(x,y+1,z)].y())*.5f);
        if (z > 0) face(currentState.getIndex(x,y,z-1), -(velocity[i].z()+velocity[currentState.getIndex(x,y,z-1)].z())*.5f);
        if (z+1 < currentState.sizeZ) face(currentState.getIndex(x,y,z+1), (velocity[i].z()+velocity[currentState.getIndex(x,y,z+1)].z())*.5f);
        if (x == 0) cell.outgoing += std::max(-velocity[i].x(), 0.f);
        if (x+1 == currentState.sizeX) cell.outgoing += std::max(velocity[i].x(), 0.f);
        if (y == 0) cell.outgoing += std::max(-velocity[i].y(), 0.f);
        if (y+1 == currentState.sizeY) cell.outgoing += std::max(velocity[i].y(), 0.f);
        if (currentState.sizeZ > 1) {
            if (z == 0) cell.outgoing += std::max(-velocity[i].z(), 0.f);
            if (z+1 == currentState.sizeZ) cell.outgoing += std::max(velocity[i].z(), 0.f);
        }
        maximumDiagonal = std::max(maximumDiagonal, cell.outgoing);
    }
    relaxation.pseudoTimeStep = maximumDiagonal > 0.f ?
        std::min(maximumPseudoTimeStep, .9f / maximumDiagonal) : maximumPseudoTimeStep;
    GridF next(dims);
    // Check the actual projected equation, including after the final iteration.
    // A tiny CFL step must never masquerade as convergence.
    for (int iteration = 0; ; ++iteration) {
        float residual = 0.f;
        for (size_t i = 0; i < currentState.size(); ++i) {
            const auto& cell = cells[i];
            double rate = double(netSource[i]) - double(cell.outgoing) * currentState[i];
            for (int n = 0; n < cell.count; ++n)
                rate += double(cell.incoming[n]) * currentState[cell.neighbor[n]];
            if (!std::isfinite(rate))
                throw std::overflow_error("Material relaxation: non-finite stationary rate");
            const double projected = currentState[i] > 0.f ? rate : std::max(0.0, rate);
            residual = std::max(residual, float(std::abs(projected)));
            next[i] = float(std::max(0.0, double(currentState[i]) + relaxation.pseudoTimeStep * rate));
        }
        for (size_t i = 0; i < next.size(); ++i)
            if (!std::isfinite(next[i]))
                throw std::overflow_error("Material relaxation: field overflow");
        relaxation.residual = residual;
        relaxation.iterations = iteration;
        if (residual <= relaxation.tolerance) {
            relaxation.converged = isStable = true;
            break;
        }
        if (iteration == maxIterations) break;
        std::swap(currentState, next);
    }
}

void EnvMaterial::update(const GridV3& waterCurrents, const GridV3& heightsGradients, float dt)
{
    relax(waterCurrents, heightsGradients, GridF(currentState.getDimensions()), 1, 1e-6f, 1e-5f, dt);
}
