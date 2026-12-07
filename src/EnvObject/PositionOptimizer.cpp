#include "PositionOptimizer.h"

#include "Graph/Pathfinding.h"
#include "Utils/Delaunay.h"

Vector3 PositionOptimizer::samplePosition(const std::function<float(const Vector3&)>& fitness,
                                         float minScore, const AABBox& bounds, const GridF& focus,
                                         const Vector3& preferredPosition, int samples)
{
    if (!fitness || samples <= 0 || focus.empty() || !std::isfinite(minScore) ||
        !bounds.min().isValid() || !bounds.max().isValid()) return Vector3::invalid;

    struct Cell { Vector3 min, max; double cumulative; };
    std::vector<Cell> cells;
    double totalFocus = 0;
    for (int y = 0; y < focus.sizeY; ++y) {
        for (int x = 0; x < focus.sizeX; ++x) {
            const Vector3 low(std::max(float(x), bounds.min().x()), std::max(float(y), bounds.min().y()));
            const Vector3 high(std::min(float(x + 1), bounds.max().x()), std::min(float(y + 1), bounds.max().y()));
            if (high.x() <= low.x() || high.y() <= low.y()) continue;
            const float mask = focus(x, y, 0);
            if (!std::isfinite(mask) || mask <= 0) continue;
            double weight = std::clamp(mask, 0.f, 1.f);
            if (preferredPosition.isValid()) {
                const float distance2 = (((low + high) * .5f) - preferredPosition.xy()).norm2();
                weight = std::min(1.0, weight / std::max(.1f, std::log(std::max(distance2, 1.f))));
            }
            totalFocus += weight * (high.x() - low.x()) * (high.y() - low.y());
            cells.push_back({low, high, totalFocus});
        }
    }
    if (cells.empty()) return Vector3::invalid;

    // Keep shared random-generator access on the caller thread. Only evaluation
    // is parallel, so changing the OpenMP thread count preserves the samples.
    std::vector<Vector3> candidates(samples);
    std::vector<float> scores(samples, 0.f);
    for (auto& candidate : candidates) {
        const double target = double(random_gen::generate()) * totalFocus;
        auto cell = std::upper_bound(cells.begin(), cells.end(), target,
                                    [](double value, const Cell& cell) { return value < cell.cumulative; });
        if (cell == cells.end()) cell = std::prev(cells.end());
        const float x = random_gen::generate(cell->min.x(), cell->max.x());
        const float y = random_gen::generate(cell->min.y(), cell->max.y());
        candidate = Vector3(std::min(x, std::nextafter(cell->max.x(), cell->min.x())),
                            std::min(y, std::nextafter(cell->max.y(), cell->min.y())));
    }
    #pragma omp parallel for if(samples >= 256)
    for (int i = 0; i < samples; ++i) {
        const float score = fitness(candidates[i]);
        if (std::isfinite(score) && score > minScore && score > 0.f) scores[i] = score;
    }
    double totalScore = 0;
    for (float score : scores) totalScore += score;
    if (totalScore <= 0) return Vector3::invalid;
    const double target = double(random_gen::generate()) * totalScore;
    double cumulative = 0;
    Vector3 lastValid = Vector3::invalid;
    for (int i = 0; i < samples; ++i) {
        if (scores[i] <= 0) continue;
        lastValid = candidates[i];
        cumulative += scores[i];
        if (cumulative > target) return candidates[i];
    }
    return lastValid;
}

Vector3 PositionOptimizer::getHighestPosition(const Vector3& seedPosition, [[maybe_unused]] const GridF& score, const GridV3& gradients)
{
    return followGradient(seedPosition, gradients, 100, true);
}

Vector3 PositionOptimizer::getLowestPosition(const Vector3& seedPosition, [[maybe_unused]] const GridF& score, const GridV3& gradients)
{
    return followGradient(seedPosition, gradients, 100, false);
}

Polyline PositionOptimizer::trackHighestPosition(const Vector3& seedPosition, [[maybe_unused]] const GridF& score, const GridV3& gradients, int maxTries, bool goUp)
{
    Vector3 pos = seedPosition;
    Polyline track;

    for (int i = 0; i < maxTries; i++) {
        track.addPoint(pos);

        auto newPos = PositionOptimizer::followGradient(pos, gradients, 1, goUp);
        if ((newPos - pos).norm2() < 1e-5) break;

        pos = newPos;
    }
    track.addPoint(pos);
    return track;
}

Vector3 PositionOptimizer::followGradient(const Vector3& seedPosition, const GridV3& gradients, int maxTries, bool goUp)
{
    Vector3 pos = seedPosition;
    float epsilon = 1e-8;
    float displaceFactor = 1.f * (goUp ? 1.f : -1.f);
    Vector3 previousDir;

    for (int i = 0; i < maxTries; i++) {
        if (!pos.isValid()) break;
        Vector3 grad = gradients.interpolate(pos);
        if (grad.norm2() < epsilon) break;

        pos += grad.normalized() * displaceFactor;
        if (grad.dot(previousDir) < 0) {
            displaceFactor *= .5f;
        }
        previousDir = grad;
    }
    return pos;
}

Polyline CurveOptimizer::getMinLengthCurveFollowingIsolevel(const Vector3& seedPosition, const GridF& score, const GridV3& gradients, float minLength)
{
    const Vector3 p = seedPosition;
    SnakeSegmentationParameters parameters;
    parameters.targetLength = minLength;
    SnakeImageFieldExplicit imageField;
    imageField.image = score;
    imageField.gradientField = gradients;

    parameters.areaCost = 0;
    parameters.collapseFirstAndLastPoint = false;
    parameters.curvatureCost = 0.01f;
    parameters.imageCost = 1.f;
    parameters.lengthCost = 1.f;
    parameters.slopeCost = 0.f; // Don't follow the slope

    auto res = SnakeSegmentation(&parameters, &imageField, Polyline({p - gradients(p).rotated90XY() * minLength * .5f, p + gradients(p).rotated90XY() * minLength * .5f}).resamplePoints(20)).runSegmentation(1000);
    return toPolyline(*res);
}

Polyline CurveOptimizer::getExactLengthCurveFollowingGradients(const Vector3& seedPosition, const GridF& score, const GridV3& gradients, float targetLength)
{
    const Vector3 p = seedPosition;
    SnakeSegmentationParameters parameters;
    parameters.targetLength = targetLength;
    SnakeImageFieldExplicit imageField;
    imageField.image = score;
    imageField.gradientField = gradients;

    parameters.areaCost = 0;
    parameters.collapseFirstAndLastPoint = false;
    parameters.curvatureCost = 0.1f;
    parameters.imageCost = 1.f;
    parameters.lengthCost = 10.f;
    parameters.slopeCost = 10.f; // Follow the slope

    auto res = SnakeSegmentation(&parameters, &imageField, Polyline({p - gradients(p).rotated90XY() * targetLength * .5f, p + gradients(p).rotated90XY() * targetLength * .5f}).resamplePoints(20)).runSegmentation(1000);
    return toPolyline(*res);
}

Polyline CurveOptimizer::getSkeletonCurve(const Vector3& seedPosition, const GridF& score, const GridV3& gradients, float targetLength)
{
    Vector3 pos = seedPosition;

    auto gradientsSmoothed = gradients.meanSmooth(5, 5, 1); //gradients.gaussianSmooth(5.f, true);
    Vector3 dir = gradientsSmoothed(pos).normalized().rotate(PI * .5f, 0, 0, 1) * targetLength * .5f;
    Polyline initialCurve = Polyline({pos - dir, pos + dir}).getPath(20);

    SnakeSegmentationParameters parameters; // = SnakeSegmentationParameters(initialCurve, score, gradients);
    SnakeImageFieldExplicit imageField;
    imageField.image = score;
    imageField.gradientField = gradients;
    // s.convergenceThreshold = 1e-3;
    parameters.curvatureCost = 0.0f;
    parameters.lengthCost = 1.0f;
    parameters.imageCost = 1.f;
    parameters.targetLength = targetLength;

    SnakeSegmentation s = SnakeSegmentation(&parameters, &imageField, initialCurve);
    int nbIterations = 10;
    for (int i = 0; i < nbIterations; i++) {
        int nbCatapillars = 3;
        float a = 0.5f + 0.5f * std::cos(float(nbCatapillars) * float(nbIterations) * 2.f * PI * float(i) / float(nbIterations - 1));
        parameters.targetLength = interpolation::inv_linear(a, targetLength * .5f, targetLength);
        s.runSegmentation(40);
        // s.contour->resamplePoints();
    }
    s.runSegmentation(50);
    if (s.contour->size() > 1 && (s.contour->get(0) - s.contour->get(-1)).norm2() < std::pow(targetLength * .3f, 2)) {
        return Polyline();
    }
    return toPolyline(*(s.contour));
}

Polyline CurveOptimizer::followIsolevel(const Vector3& seedPosition, const GridF& score, const GridV3& gradients, float minLength)
{
    Vector3 pos0 = seedPosition;
    // Vector3 dir0 = gradients.interpolate(pos0).normalized().cross(Vector3(0, 0, 1));
    Vector3 gradient;
    std::tie(pos0, gradient) = PathOptimizer::jitterToFindPointAndGradient(pos0, Vector3::invalid, gradients, 100, 5.f);
    if (!gradient.isValid())
        return Polyline();

    Vector3 dir0 = gradient.normalized().cross(Vector3(0, 0, 1));
    Vector3 pos1 = pos0;
    Vector3 dir1 = - dir0;

    float initialIsovalue = score.interpolate(seedPosition);

    Polyline path({seedPosition});

    float totalDistance = 0.f;

    for (int i = 0; i < 100; i++) {
        // Go in the two directions at the same time

        // Start at pos0:
        std::tie(pos0, gradient) = PathOptimizer::jitterToFindPointAndGradient(pos0, dir0, gradients, 100, 5.f);
        if (gradient.isValid()) {
            gradient.normalize();
            Vector3 newDir = gradient.cross(Vector3(0, 0, 1));
            dir0 = newDir * (dir0.dot(newDir) < 0 ? -1.f : 1.f);
            if (newDir.isValid()) {
                float newVal = score.interpolate(pos0 + dir0);
                Vector3 newPos0 = PathOptimizer::attractToIsovalue(pos0 + dir0, score, gradients, newVal, initialIsovalue, 1.f, 10);
                if (newPos0.isValid()) {
                    path.addPoint(newPos0); // Back
                    totalDistance += (pos0 - newPos0).norm();
                    pos0 = newPos0;
                }
            }
        }

        // Then at pos1:
        std::tie(pos1, gradient) = PathOptimizer::jitterToFindPointAndGradient(pos1, dir1, gradients, 100, 5.f);
        if (gradient.isValid()) {
            gradient.normalize();
            Vector3 newDir = gradient.cross(Vector3(0, 0, 1));
            dir1 = newDir * (dir1.dot(newDir) < 0 ? -1.f : 1.f);
            if (newDir.isValid()) {
                float newVal = score.interpolate(pos1 + dir1);
                Vector3 newPos1 = PathOptimizer::attractToIsovalue(pos1 + dir1, score, gradients, newVal, initialIsovalue, 1.f, 10);
                if (newPos1.isValid()) {
                    path.insertPoint(0, newPos1); // Front
                    totalDistance += (pos1 - newPos1).norm();
                    pos1 = newPos1;
                }
            }
        }

        // Check for a loop: P0 == Pn || P0 == Pn-1 || P1 == Pn
        float loopEpsilon = 5.f;
        if (path.size() > 5 && (path.front() - path.back()).norm2() < loopEpsilon){
            break; // Got back close to beginning
        }
        if (minLength < totalDistance || path.size() > 5000) {
            break;
        }
    }
    // Run check for detecting spiral (This is my own algo, I don't think it's a good one...)
    AABBox boundingBox = path.getAABBox();
    float ratioAreaPerimeter = (std::pow(boundingBox.dimensions().maxComp(), 2) / totalDistance);
    float ratioLimit = .5f * totalDistance / (2.f * PI); // Approximatively the ratio for a circle...
    if (ratioAreaPerimeter < ratioLimit) return Polyline();
    return path;
}

Polyline CurveOptimizer::followGradient(const Vector3& seedPosition, [[maybe_unused]] const GridF& score, const GridV3& gradients, int maxTries, bool goUp)
{
    Vector3 pos = seedPosition;
    Polyline track;

    for (int i = 0; i < maxTries; i++) {
        track.addPoint(pos);

        auto newPos = PositionOptimizer::followGradient(pos, gradients, 1, goUp);
        if ((newPos - pos).norm2() < 1e-5) break;

        pos = newPos;
    }
    track.addPoint(pos);
    return track;
}



Contour AreaOptimizer::getInitialShape(const Vector3& seedPosition, const GridF& score, const GridV3& gradients)
{
    Contour finalIsoline;
    Vector3 pos = seedPosition;
    Contour bestCurve;
    Vector3 jitterPos = pos;
    // Create a "curve" with maximal length as possible
    finalIsoline = CurveOptimizer::followIsolevel(jitterPos, score, gradients, std::numeric_limits<float>::max()); //this->computeNewObjectsShapeAtPosition(jitterPos, gradients, score, directionLength).close();
    if (finalIsoline.curve->size() > 5 && (finalIsoline.curve->front() - finalIsoline.curve->back()).norm2() < 3*3) {
        bestCurve = finalIsoline;
        bestCurve.curve->setClosed(true);
    }
    return bestCurve;
}

Contour AreaOptimizer::getAreaOptimizedShape(const Vector3& seedPosition, const GridF& score, const GridV3& gradients, float targetArea)
{
    float fakeRadius = std::sqrt(targetArea) * .5f;
    float fakeArea = PI * fakeRadius * fakeRadius;

    Contour curve = Contour::circle(fakeRadius * .5f, seedPosition, 20);
    SnakeSegmentationParameters parameters; // = SnakeSegmentationParameters(curve, score, gradients);
    SnakeImageFieldExplicit imageField;
    imageField.image = score;
    imageField.gradientField = gradients;
    // s.convergenceThreshold = 1e-3;

    parameters.connectivityCost = 0.01f;
    parameters.curvatureCost = 0.0f;
    parameters.lengthCost = 0.0f;
    parameters.areaCost = 1.f;
    parameters.imageCost = 10.0f;
    parameters.targetLength = 0;
    parameters.targetArea = fakeArea;
    parameters.collapseFirstAndLastPoint = true;
    parameters.imageInsideCoef = 1.f;
    parameters.imageBordersCoef = 0.f;

    auto res = SnakeSegmentation(&parameters, &imageField, curve.curve).runSegmentation(200);
    Polyline result(*res);
    std::cout << result.length() << " " << Contour(result).computeArea() << " / " << parameters.targetArea << std::endl;
    return result;
}

Contour AreaOptimizer::getPerimeterOptimizedShape(const Vector3& seedPosition, const GridF& score, const GridV3& gradients, float optmizedPerimeter)
{
    return Contour();
}

std::pair<Vector3, Vector3> PathOptimizer::jitterToFindPointAndGradient(const Vector3& pos, const Vector3& previousDir, const GridV3& gradients, int maxTries, float jitterMaxRadius)
{
    Vector3 gradient(false);
    for (int iTry = 0; iTry < maxTries; iTry++) {
        Vector3 jitter = Vector3::random() * (jitterMaxRadius * float(iTry) / (float(maxTries)));
        if (previousDir.isValid() && jitter.dot(previousDir) < 0) continue;
        auto testPos = pos + jitter;
        gradient = gradients.interpolate(testPos);
        if (gradient.isValid() && gradient.norm2() > 1e-8) {
            return {testPos, gradient};
        }
    }
    return {Vector3::invalid, Vector3::invalid};
}

Vector3 PathOptimizer::attractToIsovalue(const Vector3& pos, const GridF& score, const GridV3& gradients, float currentIsovalue, float targetIsovalue, float maxRectificationDistance, int nbEvaluations)
{
    float epsilon = 1e-5;
    if (std::abs(currentIsovalue - targetIsovalue) < epsilon) {
        Vector3 newGrad = gradients.interpolate(pos).normalized();
        float bestRectificationScale = 0.f;
        float closestIso = std::numeric_limits<float>::max();
        for (int i = 0; i < nbEvaluations; i++) {
            float scale = maxRectificationDistance * float(i) / float(nbEvaluations - 1) * (currentIsovalue < targetIsovalue ? 1.f : -1.f);
            float newDiff = score.interpolate(pos + newGrad * scale) - targetIsovalue;
            if (std::abs(newDiff) < closestIso) {
                closestIso = std::abs(newDiff);
                bestRectificationScale = scale;
                if (closestIso < epsilon)
                    break;
            }
        }
        return pos + newGrad * bestRectificationScale;
    }
    return pos;
}

Polyline ContinuousCurveOptimizer::traceRidge(const Vector3 &seed, const SnakeImageField &field,
                                              float targetLength, float spacing, float threshold,
                                              bool closed) {
    if (!seed.isValid() || !std::isfinite(targetLength) || targetLength <= 0 || !std::isfinite(spacing) ||
        spacing <= 0 || !std::isfinite(threshold) || threshold < 0 || !field.valid(seed) ||
        field.getImage(seed) <= threshold)
        return Polyline();
    auto tangent = [&](const Vector3 &p) {
        const float h = std::max(.5f, spacing);
        auto f = [&](float x, float y) { return field.getImage(p + Vector3(x, y)); };
        const float center = f(0, 0), xx = (f(h, 0) - 2 * center + f(-h, 0)) / (h * h),
                    yy = (f(0, h) - 2 * center + f(0, -h)) / (h * h);
        const float xy = (f(h, h) - f(h, -h) - f(-h, h) + f(-h, -h)) / (4 * h * h);
        // Eigenvector of the larger eigenvalue: the long direction of a ridge.
        const float angle = .5f * std::atan2(2 * xy, xx - yy);
        return Vector3(std::cos(angle), std::sin(angle));
    };
    auto walk = [&](Vector3 direction, float budget, const std::vector<Vector3> &other) {
        std::vector<Vector3> path{seed};
        float traveled = 0;
        const int limit = std::min(2048, int(std::ceil(budget / spacing)) + 1);
        for (int i = 0; i < limit && traveled + spacing <= budget; ++i) {
            const Vector3 p = path.back();
            Vector3 d = tangent(p);
            if (d.dot(direction) < 0)
                d = -d;
            if (d.dot(direction) < .3f)
                d = direction;
            Vector3 predicted = p + d * spacing, normal = d.rotated90XY();
            Vector3 best = Vector3::invalid;
            float bestScore = -1;
            for (int j = -2; j <= 2; ++j) {
                auto q = predicted + normal * (spacing * .25f * j);
                if (!field.valid(q))
                    continue;
                float value = field.getImage(q);
                float score = value - .02f * std::abs(float(j));
                if (value > threshold && score > bestScore) {
                    bestScore = score;
                    best = q;
                }
            }
            if (!best.isValid())
                break;
            if (closed && path.size() > 8 && (best - seed).norm() < spacing * 1.5f) {
                path.push_back(seed);
                return path;
            }
            bool returns = false;
            for (size_t j = 0; j + 3 < path.size(); ++j)
                if ((best - path[j]).norm() < spacing * .75f)
                    returns = true;
            for (const auto &q : other)
                if ((best - q).norm() < spacing * .75f && (q - seed).norm() > spacing * 2)
                    returns = true;
            if (returns)
                break;
            Polyline trial(path);
            trial.addPoint(best);
            if (!trial.checkAutointersections().empty())
                break;
            traveled += (best - p).norm();
            direction = (best - p).normalized();
            path.push_back(best);
        }
        return path;
    };
    Vector3 direction = tangent(seed);
    auto right = walk(direction, closed ? targetLength * 1.5f : targetLength * .5f, {});
    if (closed) {
        if (right.size() < 4 || (right.back() - seed).norm() > 1e-4f)
            return Polyline();
        right.pop_back();
        Polyline result(right);
        result.close();
        return result;
    }
    auto left = walk(-direction, targetLength * .5f, right);
    std::reverse(left.begin(), left.end());
    left.pop_back();
    left.insert(left.end(), right.begin(), right.end());
    return Polyline(left);
}

Polyline ContinuousCurveOptimizer::getMinLengthCurveFollowingIsolevel(
    const Vector3 &seedPosition, const std::function<float(const Vector3 &)> &func, float minLength) {
    const Vector3 p = seedPosition;
    SnakeSegmentationParameters parameters = getSnakeForMinLengthCurveFollowingIsolevel(func, minLength);
    SnakeImageFieldImplicit imageField(func, gradientFromFieldFunction(func));

    auto res = SnakeSegmentation(&parameters, &imageField,
                                 Polyline({p - imageField.gradientField(p).rotated90XY() * minLength * .5f,
                                           p + imageField.gradientField(p).rotated90XY() * minLength * .5f})
                                     .resamplePoints(20))
                   .runSegmentation(1000);
    return Polyline(*res);
}

Polyline ContinuousCurveOptimizer::getExactLengthCurveFollowingGradients(
    const Vector3 &seedPosition, const std::function<float(const Vector3 &)> &func, float targetLength) {
    const Vector3 p = seedPosition;
    SnakeSegmentationParameters parameters = getSnakeForExactLengthCurveFollowingGradients(func, targetLength);
    SnakeImageFieldImplicit imageField(func, gradientFromFieldFunction(func));
    auto res = SnakeSegmentation(&parameters, &imageField, Polyline({p - imageField.gradientField(p).rotated90XY() * targetLength * .5f, p + imageField.gradientField(p).rotated90XY() * targetLength * .5f}).resamplePoints(20)).runSegmentation(100);
    return Polyline(*res);
}

Polyline ContinuousCurveOptimizer::getSkeletonCurve(const Vector3& seedPosition, const std::function<float (const Vector3& )>& func, float targetLength)
{
    const Vector3 p = seedPosition;
    SnakeSegmentationParameters parameters = getSnakeForSkeletonCurve(func, targetLength);
    SnakeImageFieldImplicit imageField(func, gradientFromFieldFunction(func));
    Vector3 dir = imageField.gradientField(p).normalized().rotate(PI * .5f, 0, 0, 1) * targetLength * .5f;
    Polyline initialCurve = Polyline({p - dir, p + dir}).getPath(20);
    SnakeSegmentation s = SnakeSegmentation(&parameters, &imageField, initialCurve);
    int nbIterations = 10;
    for (int i = 0; i < nbIterations; i++) {
        int nbCatapillars = 3;
        float a = 0.5f + 0.5f * std::cos(float(nbCatapillars) * float(nbIterations) * 2.f * PI * float(i) / float(nbIterations - 1));
        parameters.targetLength = interpolation::inv_linear(a, targetLength * .5f, targetLength);
        s.runSegmentation(40);
        // s.contour->resamplePoints(s.contour.size() + 1);
    }
    s.runSegmentation(50);
    if (s.contour->size() > 1 && (s.contour->get(0) - s.contour->get(-1)).norm2() < std::pow(targetLength * .3f, 2)) {
        return Polyline();
    }
    return Polyline(*s.contour);
}

Polyline ContinuousCurveOptimizer::followIsolevel(const Vector3& seedPosition, const std::function<float (const Vector3& )>& func, float minLength)
{
    Vector3 pos0 = seedPosition;
    // Vector3 dir0 = gradients.interpolate(pos0).normalized().cross(Vector3(0, 0, 1));
    auto gradients = gradientFromFieldFunction(func);
    Vector3 gradient;
    std::tie(pos0, gradient) = ContinuousPathOptimizer::jitterToFindPointAndGradient(pos0, Vector3::invalid, gradients, 100, 5.f);
    if (!gradient.isValid())
        return Polyline();

    Vector3 dir0 = gradient.normalized().cross(Vector3(0, 0, 1));
    Vector3 pos1 = pos0;
    Vector3 dir1 = - dir0;

    float initialIsovalue = func(seedPosition);

    Polyline path({seedPosition});

    float totalDistance = 0.f;

    for (int i = 0; i < 100; i++) {
        // Go in the two directions at the same time

        // Start at pos0:
        std::tie(pos0, gradient) = ContinuousPathOptimizer::jitterToFindPointAndGradient(pos0, dir0, gradients, 100, 5.f);
        if (gradient.isValid()) {
            gradient.normalize();
            Vector3 newDir = gradient.cross(Vector3(0, 0, 1));
            dir0 = newDir * (dir0.dot(newDir) < 0 ? -1.f : 1.f);
            if (newDir.isValid()) {
                float newVal = func(pos0 + dir0);
                Vector3 newPos0 = ContinuousPathOptimizer::attractToIsovalue(pos0 + dir0, func, newVal, initialIsovalue, 1.f, 10);
                if (newPos0.isValid()) {
                    path.addPoint(newPos0); // Back
                    totalDistance += (pos0 - newPos0).norm();
                    pos0 = newPos0;
                }
            }
        }

        // Then at pos1:
        std::tie(pos1, gradient) = ContinuousPathOptimizer::jitterToFindPointAndGradient(pos1, dir1, gradients, 100, 5.f);
        if (gradient.isValid()) {
            gradient.normalize();
            Vector3 newDir = gradient.cross(Vector3(0, 0, 1));
            dir1 = newDir * (dir1.dot(newDir) < 0 ? -1.f : 1.f);
            if (newDir.isValid()) {
                float newVal = func(pos1 + dir1);
                Vector3 newPos1 = ContinuousPathOptimizer::attractToIsovalue(pos1 + dir1, func, newVal, initialIsovalue, 1.f, 10);
                if (newPos1.isValid()) {
                    path.insertPoint(0, newPos1); // Front
                    totalDistance += (pos1 - newPos1).norm();
                    pos1 = newPos1;
                }
            }
        }

        // Check for a loop: P0 == Pn || P0 == Pn-1 || P1 == Pn
        float loopEpsilon = 5.f;
        if (path.size() > 5 && (path.front() - path.back()).norm2() < loopEpsilon){
            break; // Got back close to beginning
        }
        if (minLength < totalDistance || path.size() > 5000) {
            break;
        }
    }
    // Run check for detecting spiral (This is my own algo, I don't think it's a good one...)
    AABBox boundingBox = path.getAABBox();
    float ratioAreaPerimeter = (std::pow(boundingBox.dimensions().maxComp(), 2) / totalDistance);
    float ratioLimit = .5f * totalDistance / (2.f * PI); // Approximatively the ratio for a circle...
    if (ratioAreaPerimeter < ratioLimit) return Polyline();
    return path;
}

Polyline ContinuousCurveOptimizer::followGradient(const Vector3& seedPosition, const std::function<float (const Vector3& )>& func, int maxTries, bool goUp)
{
    Vector3 pos = seedPosition;
    Polyline track;

    auto gradients = gradientFromFieldFunction(func);

    for (int i = 0; i < maxTries; i++) {
        track.addPoint(pos);

        auto newPos = ContinuousPositionOptimizer::followGradient(pos, gradients, 1, goUp);
        if ((newPos - pos).norm2() < 1e-5) break;

        pos = newPos;
    }
    track.addPoint(pos);
    return track;
}

SnakeSegmentationParameters ContinuousCurveOptimizer::getSnakeForMinLengthCurveFollowingIsolevel(const std::function<float (const Vector3& )> &func, float minLength)
{
    SnakeSegmentationParameters s;
    s.targetLength = minLength;

    s.areaCost = 0;
    s.collapseFirstAndLastPoint = false;
    s.curvatureCost = 0.01f;
    s.imageCost = 1.f;
    s.lengthCost = 1.f;
    s.slopeCost = 0.f; // Don't follow the slope
    return s;
}

SnakeSegmentationParameters ContinuousCurveOptimizer::getSnakeForExactLengthCurveFollowingGradients(const std::function<float (const Vector3& )> &func, float targetLength)
{
    SnakeSegmentationParameters s;
    s.targetLength = targetLength;

    s.areaCost = 0;
    s.collapseFirstAndLastPoint = false;
    s.curvatureCost = 0.1f;
    s.imageCost = 1.f;
    s.lengthCost = 10.f;
    s.slopeCost = 10.f; // Follow the slope
    return s;
}

SnakeSegmentationParameters ContinuousCurveOptimizer::getSnakeForSkeletonCurve(const std::function<float (const Vector3& )> &func, float targetLength)
{
    SnakeSegmentationParameters s;
    // s.convergenceThreshold = 1e-3;
    s.curvatureCost = 0.0f;
    s.lengthCost = 1.0f;
    s.imageCost = 1.f;
    s.targetLength = targetLength;
    return s;
}












Vector3 ContinuousPositionOptimizer::getHighestPosition(const Vector3& seedPosition, const std::function<float (const Vector3& )>& func)
{
    return followGradient(seedPosition, gradientFromFieldFunction(func), 100, true);
}

Vector3 ContinuousPositionOptimizer::getLowestPosition(const Vector3& seedPosition, const std::function<float (const Vector3& )>& func)
{
    return followGradient(seedPosition, gradientFromFieldFunction(func), 100, false);
}

Polyline ContinuousPositionOptimizer::trackHighestPosition(const Vector3& seedPosition, const std::function<float (const Vector3& )>& func, int maxTries, bool goUp)
{
    Vector3 pos = seedPosition;
    Polyline track;

    auto gradients = gradientFromFieldFunction(func);

    for (int i = 0; i < maxTries; i++) {
        track.addPoint(pos);

        auto newPos = ContinuousPositionOptimizer::followGradient(pos, gradients, 1, goUp);
        if ((newPos - pos).norm2() < 1e-5) break;

        pos = newPos;
    }
    track.addPoint(pos);
    return track;
}

Vector3 ContinuousPositionOptimizer::followGradient(const Vector3& seedPosition, const std::function<Vector3 (const Vector3& )>& gradients, int maxTries, bool goUp)
{
    Vector3 pos = seedPosition;
    float epsilon = 1e-8;
    float displaceFactor = 1.f * (goUp ? 1.f : -1.f);
    Vector3 previousDir;

    for (int i = 0; i < maxTries; i++) {
        if (!pos.isValid()) break;
        Vector3 grad = gradients(pos);
        if (grad.norm2() < epsilon) break;

        pos += grad.normalized() * displaceFactor;
        if (grad.dot(previousDir) < 0) {
            displaceFactor *= .5f;
        }
        previousDir = grad;
    }
    return pos;
}











std::pair<Vector3, Vector3> ContinuousPathOptimizer::jitterToFindPointAndGradient(const Vector3& pos, const Vector3& previousDir, const std::function<Vector3 (const Vector3& )>& gradients, int maxTries, float jitterMaxRadius)
{
    Vector3 gradient(false);
    for (int iTry = 0; iTry < maxTries; iTry++) {
        Vector3 jitter = Vector3::random() * (jitterMaxRadius * float(iTry) / (float(maxTries)));
        if (previousDir.isValid() && jitter.dot(previousDir) < 0) continue;
        auto testPos = pos + jitter;
        gradient = gradients(testPos);
        if (gradient.isValid() && gradient.norm2() > 1e-8) {
            return {testPos, gradient};
        }
    }
    return {Vector3::invalid, Vector3::invalid};
}

Vector3 ContinuousPathOptimizer::attractToIsovalue(const Vector3& pos, const std::function<float (const Vector3& )>& func, float currentIsovalue, float targetIsovalue, float maxRectificationDistance, int nbEvaluations)
{
    float epsilon = 1e-5;
    auto gradients = gradientFromFieldFunction(func);

    if (std::abs(currentIsovalue - targetIsovalue) < epsilon) {
        Vector3 newGrad = gradients(pos).normalized();
        float bestRectificationScale = 0.f;
        float closestIso = std::numeric_limits<float>::max();
        for (int i = 0; i < nbEvaluations; i++) {
            float scale = maxRectificationDistance * float(i) / float(nbEvaluations - 1) * (currentIsovalue < targetIsovalue ? 1.f : -1.f);
            float newDiff = func(pos + newGrad * scale) - targetIsovalue;
            if (std::abs(newDiff) < closestIso) {
                closestIso = std::abs(newDiff);
                bestRectificationScale = scale;
                if (closestIso < epsilon)
                    break;
            }
        }
        return pos + newGrad * bestRectificationScale;
    }
    return pos;
}














Contour ContinuousAreaOptimizer::getInitialShape(const Vector3& seedPosition, const std::function<float (const Vector3& )>& func)
{
    Contour finalIsoline;
    Vector3 pos = seedPosition;
    Contour bestCurve;
    Vector3 jitterPos = pos;
    // Create a "curve" with maximal length as possible
    finalIsoline = ContinuousCurveOptimizer::followIsolevel(jitterPos, func, std::numeric_limits<float>::max()); //this->computeNewObjectsShapeAtPosition(jitterPos, gradients, score, directionLength).close();
    if (finalIsoline.curve->size() > 5 && (finalIsoline.curve->front() - finalIsoline.curve->back()).norm2() < 3*3) {
        bestCurve = finalIsoline;
        bestCurve.curve->setClosed(true);
    }
    return bestCurve;
}

Contour ContinuousAreaOptimizer::getAreaOptimizedShape(const Vector3& seedPosition, const std::function<float (const Vector3& )>& func, float targetArea)
{
    float fakeRadius = std::sqrt(targetArea) * .5f;

    Contour curve = Contour::circle(fakeRadius * .5f, seedPosition, 20);
    SnakeSegmentationParameters parameters = getSnakeForAreaOptimizedShape(func, targetArea);
    SnakeImageFieldImplicit imageField(func);
    auto res = SnakeSegmentation(&parameters, &imageField, curve.curve).runSegmentation(20);
    curve = Contour(res->clone());
    std::cout << curve.curve->length() << " " << curve.computeArea() << " / " << parameters.targetArea << std::endl;
    return curve;
}

SnakeSegmentationParameters ContinuousAreaOptimizer::getSnakeForAreaOptimizedShape(const std::function<float (const Vector3& )> &func, float targetArea)
{
    SnakeSegmentationParameters s;
    // s.convergenceThreshold = 1e-3;

    s.connectivityCost = 0.01f;
    s.curvatureCost = 0.0f;
    s.lengthCost = 0.0f;
    s.areaCost = 1.f;
    s.imageCost = 10.0f;
    s.targetLength = 0;
    s.targetArea = targetArea;
    s.collapseFirstAndLastPoint = true;
    s.imageInsideCoef = 1.f;
    s.imageBordersCoef = 0.f;
    return s;
}

Contour ContinuousAreaOptimizer::getPerimeterOptimizedShape(const Vector3& seedPosition, const std::function<float (const Vector3& )>& func, float optmizedPerimeter)
{
    return Contour();
}

SnakeSegmentationParameters ContinuousAreaOptimizer::getSnakeForPerimeterOptimizedShape(const std::function<float (const Vector3& )> &func, float optmizedPerimeter)
{
    return SnakeSegmentationParameters();
}
