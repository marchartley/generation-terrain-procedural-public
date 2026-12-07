#include "WarpedFluidSimulation.h"
#include <array>
#include <limits>
#include <stdexcept>

WarpedFluidSimulation::WarpedFluidSimulation()
{
}

WarpedFluidSimulation::WarpedFluidSimulation(int x, int y, [[maybe_unused]] int z)
    : FluidSimulation(x, y, 1)
{
    this->usesTrianglesBoundaries = false;
    this->usesGridBoundaries = true;
    this->recomputeVelocities();
}

void WarpedFluidSimulation::step()
{
    // Nothing to do
    currentStep++;
}

void WarpedFluidSimulation::handleCollisions()
{
    // Nothing to do
}

GridV3 WarpedFluidSimulation::getVelocities(int newSizeX, int newSizeY, int newSizeZ)
{
    if (_cachedStep != currentStep) {
        _cachedStep = currentStep;
        _cachedVelocity = velocities;
    }
    return _cachedVelocity.resize(newSizeX, newSizeY, newSizeZ);
}

Vector3 WarpedFluidSimulation::getVelocity(int x, int y, int z)
{
    return FluidSimulation::getVelocity(x, y, z);
}

void WarpedFluidSimulation::addVelocity([[maybe_unused]] int x, [[maybe_unused]] int y, [[maybe_unused]] int z, [[maybe_unused]] const Vector3 &amount)
{
    // No velocity added for now.
//    velocities.at(x, y, z) += amount;
}


void WarpedFluidSimulation::setObstacles(const GridF &obstacles)
{
    this->obstacleGrid = GridF(this->dimensions);
    auto resizedObstacles = obstacles.resize(this->dimensions.x(), this->dimensions.y(), obstacles.sizeZ);
    for (int x = 0; x < resizedObstacles.sizeX; x++) {
        for (int y = 0; y < resizedObstacles.sizeY; y++) {
            float height = 0;
            while(resizedObstacles.at(x, y, resizedObstacles.sizeZ - height) <= 0 && height < resizedObstacles.sizeZ)
                height++;
            obstacleGrid.at(x, y) = height / float(obstacles.sizeZ);
        }
    }
//    std::cout << obstacleGrid.displayValues() << std::endl;
//    std::cout << obstacleGrid.displayAsPlot() << std::endl;
    this->recomputeVelocities();
}

void WarpedFluidSimulation::recomputeVelocities()
{
    int width = this->dimensions.x();
    int height = this->dimensions.y();
    velocities = GridV3(width, height);

    Vector3 wind = mainDirection;
    GridF augmentedObstacles = obstacleGrid * 1.f;

    std::vector<int> gaussRadii = {3, 5};
    std::vector<float> warpCoefs = {.8f, 1.2f};
    std::vector<float> deviationCoefs = {300.f, 50.f};
    std::vector<GridV3> gradients(gaussRadii.size());
    for (size_t i = 0; i < gradients.size(); i++) {
        auto& grad = gradients[i];
        float radius = gaussRadii[i];
        auto smoothed = augmentedObstacles.meanSmooth(radius, radius, 1, true);
        grad = -smoothed.gradient();

        for (int x = 0; x < grad.sizeX; x++) {
            for (int y = 0; y < grad.sizeY; y++) {
                if (x <= radius || y <= radius || x >= grad.sizeX - radius || y >= grad.sizeY - radius) {
                    grad(x, y) = grad(x + radius, y + radius);
                }
            }
        }
    }

    for (int x = 0; x < width; x++)
    {
        for (int y = 0; y < height; y++)
        {
            Vector3 vP = wind * (1.f + 5 * float(std::pow(10.f, -3)) * augmentedObstacles(x, y));
            Vector3 sumWivP;

            for (size_t i = 0; i < gradients.size(); i++) {
                auto& gradient1 = gradients[i](x, y);
                float al1 = gradient1.length();
                Vector3 orthGrad1 = (Vector3(0, 0, 1).cross(gradient1)).normalized();
                if (vP.dot(orthGrad1) <= 0)
                {
                    orthGrad1 = orthGrad1 * -1.f;
                }

                sumWivP += warpCoefs[i] * ((1 - al1) * vP + al1 * deviationCoefs[i] * orthGrad1);
            }
            this->velocities(x, y) = sumWivP;
        }
    }
    this->_cachedStep++;
}

void WarpedFluidSimulation::addObstacles(const GridF &obstacles)
{
    GridF addedObstacleGrid;
    addedObstacleGrid = GridF(obstacles.sizeX, obstacles.sizeY);
    for (int x = 0; x < obstacles.sizeX; x++) {
        for (int y = 0; y < obstacles.sizeY; y++) {
            float height = 0;
            while(obstacles.at(x, y, obstacles.sizeZ - height) <= 0 && height < obstacles.sizeZ)
                height++;
            addedObstacleGrid.at(x, y) = height / float(obstacles.sizeZ);
        }
    }
    return this->setObstacles(this->obstacleGrid + addedObstacleGrid);
}


TerrainFlowResult WarpedFluidSimulation::terrainResponse(const GridF& surface, float waterLevel,
                                                        const GridV3& ambient, int maxIterations)
{
    if (surface.getDimensions() != ambient.getDimensions() || surface.sizeZ != 1 ||
        !std::isfinite(waterLevel) || maxIterations < 0)
        throw std::invalid_argument("Terrain flow requires matching 2D fields, finite water level and nonnegative iteration budget");
    TerrainFlowResult result;
    result.depth = GridF(surface.getDimensions());
    result.velocities = GridV3(surface.getDimensions());
    result.faceDischarge = GridV3(surface.getDimensions());
    const size_t count = surface.size();
    for (size_t i = 0; i < count; ++i) {
        if (!std::isfinite(surface[i]) || !std::isfinite(ambient[i].x()) ||
            !std::isfinite(ambient[i].y()) || !std::isfinite(ambient[i].z()))
            throw std::invalid_argument("Non-finite terrain flow input");
        const double depth = std::max(0.0, double(waterLevel)-surface[i]);
        if (depth > std::numeric_limits<float>::max()) throw std::overflow_error("Terrain depth overflow");
        result.depth[i] = float(depth);
    }
    struct Cell {
        std::array<size_t,4> neighbor{};
        std::array<double,4> coefficient{}, forcing{};
        double diagonal = 0, source = 0;
        int color = 0;
    };
    std::vector<Cell> cells(count);
    std::vector<double> potential(count, 0.0);
    double sourceScale = 0;
    for (size_t i = 0; i < count; ++i) {
        const auto [x,y,z] = surface.getCoord(i);
        auto& cell = cells[i];
        cell.color = (x+y)%2;
        cell.neighbor = {x>0 ? i-1 : count, x+1<surface.sizeX ? i+1 : count,
                         y>0 ? i-surface.sizeX : count, y+1<surface.sizeY ? i+surface.sizeX : count};
        if (result.depth[i] <= 0) continue;
        for (int face = 0; face < 4; ++face) {
            const size_t j = cell.neighbor[face];
            const double hi = result.depth[i];
            double h = hi;
            const double ui = face<2 ? ambient[i].x() : ambient[i].y();
            double u = ui;
            if (j != count) {
                const double hj = result.depth[j];
                if (hj <= 0) continue; // impermeable wet/dry face
                h = 2.0*hi*hj/(hi+hj);
                u = .5*(ui + (face<2 ? ambient[j].x() : ambient[j].y()));
            }
            // Exterior potential zero, half-cell distance to open boundary.
            cell.coefficient[face] = h * (j == count ? 2.0 : 1.0);
            cell.forcing[face] = h*u*(face%2 == 0 ? -1.0 : 1.0);
            cell.diagonal += cell.coefficient[face];
            cell.source += cell.forcing[face];
        }
        sourceScale = std::max(sourceScale, std::abs(cell.source));
    }
    result.tolerance = 1e-7 + 1e-6*sourceScale;
    // Solve div(h*(U-grad(phi)))=0 with red-black SOR. Closed pools may
    // have an arbitrary potential constant; only fluxes affect the result.
    for (int iteration = 0; ; ++iteration) {
        double residual = 0;
        for (size_t i = 0; i < count; ++i) {
            const auto& cell = cells[i];
            double divergence = cell.source + cell.diagonal*potential[i];
            for (int face=0; face<4; ++face)
                if (cell.neighbor[face] != count)
                    divergence -= cell.coefficient[face]*potential[cell.neighbor[face]];
            if (!std::isfinite(divergence)) throw std::overflow_error("Terrain flow projection overflow");
            residual = std::max(residual, std::abs(divergence));
        }
        if (!std::isfinite(residual)) throw std::overflow_error("Terrain flow projection overflow");
        result.residual = residual;
        result.iterations = iteration;
        if (residual <= result.tolerance) { result.converged = true; break; }
        if (iteration == maxIterations) break;
        for (int color=0; color<2; ++color) for (size_t i=0; i<count; ++i) {
            const auto& cell = cells[i];
            if (cell.color != color || cell.diagonal == 0) continue;
            double target = -cell.source;
            for (int face=0; face<4; ++face)
                if (cell.neighbor[face] != count)
                    target += cell.coefficient[face]*potential[cell.neighbor[face]];
            potential[i] += 1.7*(target/cell.diagonal-potential[i]);
        }
    }
    for (size_t i=0; i<count; ++i) {
        if (result.depth[i] <= 0) continue;
        const auto& cell = cells[i];
        std::array<double,4> discharge{};
        for (int face=0; face<4; ++face) {
            const size_t j = cell.neighbor[face];
            discharge[face] = cell.forcing[face] + cell.coefficient[face]*(potential[i]-(j==count ? 0 : potential[j]));
            if (j == count) result.boundaryFlux += discharge[face];
        }
        result.faceDischarge[i] = Vector3(discharge[1], discharge[3], 0);
        result.velocities[i] = Vector3((discharge[1]-discharge[0])/(2*result.depth[i]),
                                      (discharge[3]-discharge[2])/(2*result.depth[i]), 0);
        if (!std::isfinite(result.velocities[i].x()) || !std::isfinite(result.velocities[i].y()))
            throw std::overflow_error("Terrain current overflow");
    }
    constrainToWater(result.velocities, result.depth);
    return result;
}

void WarpedFluidSimulation::constrainToWater(GridV3& current, const GridF& depth)
{
    if (current.getDimensions() != depth.getDimensions() || depth.sizeZ != 1)
        throw std::invalid_argument("Water current mask requires matching 2D fields");
    for (size_t i=0; i<depth.size(); ++i) {
        if (depth[i] <= 0) { current[i] = Vector3(); continue; }
        const auto [x,y,z] = depth.getCoord(i);
        if ((x>0 && depth[i-1]<=0) || (x+1<depth.sizeX && depth[i+1]<=0)) current[i].x() = 0;
        if ((y>0 && depth[i-depth.sizeX]<=0) || (y+1<depth.sizeY && depth[i+depth.sizeX]<=0)) current[i].y() = 0;
        current[i].z() = 0;
    }
}
