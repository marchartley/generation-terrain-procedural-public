#include "SnakeSegmentation.h"
#include "Curves/Contour.h"
#include <algorithm>
#include <limits>
#include <stdexcept>

namespace {
float polygonArea(const Curve &c) {
    double a = 0;
    for (size_t i = 0; i < c.size(); ++i) {
        auto p = c.get(i), q = c.get((i + 1) % c.size());
        a += double(p.x()) * q.y() - double(q.x()) * p.y();
    }
    return float(std::abs(a) * .5);
}
bool finiteCurve(const Curve &c) {
    for (const auto &p : c)
        if (!p.isValid())
            return false;
    return true;
}
} // namespace

SnakeSegmentation::SnakeSegmentation() : SnakeSegmentation(nullptr, nullptr) {}
SnakeSegmentation::SnakeSegmentation(std::shared_ptr<Curve> c) : SnakeSegmentation(nullptr, nullptr, c) {}
SnakeSegmentation::SnakeSegmentation(SnakeSegmentationParameters *p, SnakeImageField *f,
                                     std::shared_ptr<Curve> c)
    : contour(c), params(p), field(f) {}
SnakeSegmentation::SnakeSegmentation(const Curve &c) : SnakeSegmentation(std::shared_ptr<Curve>(c.clone())) {}
SnakeSegmentation::SnakeSegmentation(SnakeSegmentationParameters *p, SnakeImageField *f, const Curve &c)
    : SnakeSegmentation(p, f, std::shared_ptr<Curve>(c.clone())) {}

std::shared_ptr<Curve> SnakeSegmentation::discretize(const Curve &c, float spacing) {
    if (!std::isfinite(spacing) || spacing <= 0)
        throw std::invalid_argument("Snake sample spacing must be positive");
    std::vector<Vector3> points;
    for (const auto &p : c) {
        if (!p.isValid())
            throw std::invalid_argument("Non-finite snake vertex");
        if (points.empty() || (p - points.back()).norm2() > 1e-10f)
            points.push_back(p);
    }
    if (c.isClosed() && points.size() > 1 && (points.front() - points.back()).norm2() < 1e-10f)
        points.pop_back();
    auto result = std::make_shared<Polyline>(points);
    result->setClosed(c.isClosed());
    if (points.size() < 2)
        return result;
    const int edges = int(points.size()) - (c.isClosed() ? 0 : 1);
    std::vector<float> lengths(edges);
    float length = 0;
    for (int i = 0; i < edges; ++i) {
        lengths[i] = (points[(i + 1) % points.size()] - points[i]).norm();
        length += lengths[i];
    }
    if (length < 1e-6f)
        return result;
    // Keep significant bends in addition to uniform arc-length samples. Joining
    // samples across an omitted corner would cut through unsupported material.
    std::vector<float> distances;
    float accumulated = 0;
    for (int i = 0; i < int(points.size()); ++i) {
        if (c.isClosed() || (i > 0 && i < int(points.size()) - 1)) {
            auto left = points[i] - points[(i + points.size() - 1) % points.size()];
            auto right = points[(i + 1) % points.size()] - points[i];
            if (left.normalized().dot(right.normalized()) < std::cos(.15f))
                distances.push_back(accumulated);
        }
        if (i < edges)
            accumulated += lengths[i];
    }
    // Pathological inputs exceeding the solver budget use uniform resolution.
    if (distances.size() > 128)
        distances.clear();
    const int count = std::clamp(int(std::min(255.f, std::ceil(length / spacing))) + (c.isClosed() ? 0 : 1),
                                 c.isClosed() ? 3 : 2, 256 - int(distances.size()));
    for (int i = 0; i < count; ++i)
        distances.push_back(length * float(i) / float(count - (c.isClosed() ? 0 : 1)));
    std::sort(distances.begin(), distances.end());
    distances.erase(std::unique(distances.begin(), distances.end(),
                                [](float a, float b) { return std::abs(a - b) < 1e-5f; }),
                    distances.end());
    std::vector<Vector3> samples;
    int edge = 0;
    float start = 0;
    for (float distance : distances) {
        while (edge < edges - 1 && start + lengths[edge] < distance) {
            start += lengths[edge++];
        }
        float t = lengths[edge] > 0 ? std::clamp((distance - start) / lengths[edge], 0.f, 1.f) : 0;
        samples.push_back(points[edge] * (1 - t) + points[(edge + 1) % points.size()] * t);
    }
    result = std::make_shared<Polyline>(samples);
    result->setClosed(c.isClosed());
    return result;
}

float SnakeSegmentation::energy(const Curve &c) const {
    if (!params || !field)
        throw std::logic_error("Snake needs parameters and a field");
    if (c.size() < (c.isClosed() ? 3u : 2u) || !finiteCurve(c))
        return std::numeric_limits<float>::infinity();
    const int n = int(c.size()), edges = n - (c.isClosed() ? 0 : 1);
    double length = 0, border = 0, bending = 0, variance = 0;
    std::vector<float> lengths(edges);
    for (int i = 0; i < edges; ++i) {
        auto a = c.get(i), b = c.get((i + 1) % n);
        if (!field->valid(a) || !field->valid(b))
            return std::numeric_limits<float>::infinity();
        const float l = (b - a).norm();
        if (l < 1e-6f)
            return std::numeric_limits<float>::infinity();
        lengths[i] = l;
        length += l;
        // Quadrature over segments, not just control-point fitness.
        if (params->imageCost != 0 && !regionObjective) {
            const int samples = 4;
            double value = 0;
            for (int j = 0; j < samples; ++j) {
                auto p = a + (b - a) * ((j + .5f) / samples);
                float f = getImageAt(p);
                if (!std::isfinite(f))
                    return std::numeric_limits<float>::infinity();
                value += f;
            }
            border += l * value / samples;
        }
    }
    const double h = length / edges;
    for (float l : lengths)
        variance += (l - h) * (l - h) / (h * h * edges);
    for (int i = c.isClosed() ? 0 : 1; i < (c.isClosed() ? n : n - 1); ++i) {
        auto a = c.get((i + n - 1) % n), b = c.get(i), d = c.get((i + 1) % n);
        const float left = (b - a).norm(), right = (d - b).norm();
        // Integral of squared turning rate, with actual adjacent edge lengths.
        auto turn = (d - b) / right - (b - a) / left;
        bending += turn.norm2() / std::max(.0001f, (left + right) * .5f);
    }
    double attraction = regionObjective && params->imageCost!=0 ? regionObjective(c) : border / length;
    if(!std::isfinite(attraction))return std::numeric_limits<float>::infinity();
    if (!regionObjective && c.isClosed() && params->imageInsideCoef > 0 && params->imageCost != 0) {
        const auto q=RegionQuadrature::build(c.getPath(),params->sampleSpacing);
        if(!q.valid)return std::numeric_limits<float>::infinity();
        double integral=0;
        for(const auto& sample:q.interior){
            const float value=getImageAt(sample.position);
            if(!field->valid(sample.position)||!std::isfinite(value))return std::numeric_limits<float>::infinity();
            integral+=sample.weight*value;
        }
        const double weights=params->imageBordersCoef+params->imageInsideCoef;
        if(weights>0)attraction=(params->imageBordersCoef*attraction+params->imageInsideCoef*integral/q.area)/weights;
    }
    double e = -params->imageCost * attraction + params->curvatureCost * bending +
               params->connectivityCost * variance;
    if (params->lengthCost > 0) {
        double d = (length - params->targetLength) / std::max(1.f, params->targetLength);
        e += params->lengthCost * d * d;
    }
    if (params->areaCost > 0 && c.isClosed()) {
        double d = (polygonArea(c) - params->targetArea) / std::max(1.f, params->targetArea);
        e += params->areaCost * d * d;
    }
    if (params->positionCost > 0 && position.isValid())
        e += params->positionCost * (c.center() - position).norm2() / std::max(1., length * length);
    // Open gradient-following paths have a defined high-to-low endpoint term.
    if (params->slopeCost != 0 && !c.isClosed())
        e += params->slopeCost * (getImageAt(c.back()) - getImageAt(c.front()));
    return std::isfinite(e) ? float(e) : std::numeric_limits<float>::infinity();
}

std::shared_ptr<Curve> SnakeSegmentation::updateContour(std::shared_ptr<Curve> input, float maxStep) {
    if (!input || !params || !field)
        throw std::invalid_argument("Incomplete snake");
    auto old = std::shared_ptr<Curve>(input->clone());
    if (!std::isfinite(maxStep) || maxStep <= 0 || input->size() < 2)
        return old;
    const float before = energy(*old);
    if (!std::isfinite(before))
        return old;
    // Symmetric numerical derivatives of the SAME energy used for acceptance.
    // Gradients retain magnitude; only the final displacement is bounded.
    const float epsilon = std::max(.001f, params->sampleSpacing * .02f);
    std::vector<Vector3> gradients(old->size());
    auto work = std::shared_ptr<Curve>(old->clone());
    for (size_t i = 0; i < old->size(); ++i) {
        const auto p = old->get(i);
        for (int axis = 0; axis < 2; ++axis) {
            Vector3 delta(axis == 0 ? epsilon : 0, axis == 1 ? epsilon : 0);
            work->setPoint(i, p + delta);
            float plus = energy(*work);
            work->setPoint(i, p - delta);
            float minus = energy(*work);
            work->setPoint(i, p);
            float d = std::isfinite(plus) && std::isfinite(minus) ? (plus - minus) / (2 * epsilon)
                      : std::isfinite(plus)                       ? (plus - before) / epsilon
                      : std::isfinite(minus)                      ? (before - minus) / epsilon
                                                                  : 0;
            if (axis == 0)
                gradients[i].x() = d;
            else
                gradients[i].y() = d;
        }
    }
    // Symmetric Neumann diffusion preconditions the descent direction. This
    // damps stiff vertex-to-vertex modes without erasing force magnitudes or
    // slowing a coherent translation to the bending term's stability limit.
    for (int pass = 0; pass < 12; ++pass) {
        auto smooth = gradients;
        for (size_t i = 0; i < gradients.size(); ++i) {
            const size_t prev = i ? i - 1 : (old->isClosed() ? gradients.size() - 1 : i);
            const size_t next = i + 1 < gradients.size() ? i + 1 : (old->isClosed() ? 0 : i);
            smooth[i] = gradients[i] * .5f + (gradients[prev] + gradients[next]) * .25f;
        }
        gradients.swap(smooth);
    }
    // Mean field energies distribute the force over vertices. Compensate for
    // resolution in the learning rate, not by normalizing individual forces.
    float rate = params->learningRate * float(old->size());
    for (int trial = 0; trial < 14; ++trial) {
        auto candidate = std::shared_ptr<Curve>(old->clone());
        for (size_t i = 0; i < old->size(); ++i) {
            auto move = gradients[i] * rate;
            move.maxMagnitude(maxStep);
            candidate->setPoint(i, old->get(i) - move);
        }
        const float after = energy(*candidate);
        if (after < before - params->energyTolerance && candidate->checkAutointersections().empty())
            return candidate;
        rate *= .5f;
    }
    return old;
}

std::shared_ptr<Curve> SnakeSegmentation::runSegmentation(std::shared_ptr<Curve> input, int iterations) {
    if (!input || !params || !field || iterations < 0)
        throw std::invalid_argument("Invalid snake run");
    if (!std::isfinite(params->sampleSpacing) || params->sampleSpacing <= 0 ||
        !std::isfinite(params->learningRate) || params->learningRate <= 0)
        throw std::invalid_argument("Invalid snake resolution or learning rate");
    auto topology = std::shared_ptr<Curve>(input->clone());
    topology->setClosed(params->collapseFirstAndLastPoint);
    // Repeated one-step relaxation must not cut corners by remeshing before
    // the objective is measured. Retain an already resolved valid polyline.
    bool resolved = topology->size() <= 256;
    for (int i = 0; i < topology->numSegments(); ++i) {
        const float length = (topology->get(i + 1) - topology->get(i)).norm();
        resolved =
            resolved && std::isfinite(length) && length > 1e-5f && length <= params->sampleSpacing * 1.5f;
    }
    auto current = resolved ? std::shared_ptr<Curve>(new Polyline(*topology))
                            : discretize(*topology, params->sampleSpacing);
    current->setClosed(topology->isClosed());
    energyHistory.clear();
    if (current->size() < (current->isClosed() ? 3u : 2u))
        return current;
    energyHistory.push_back(energy(*current));
    for (int i = 0; i < iterations; ++i) {
        auto next = updateContour(current, stepSize);
        float value = energy(*next);
        energyHistory.push_back(value);
        float displacement = 0;
        for (size_t j = 0; j < current->size(); ++j)
            displacement = std::max(displacement, (next->get(j) - current->get(j)).norm());
        current = next;
        if (displacement < params->convergenceTolerance)
            break;
    }
    return current;
}
std::shared_ptr<Curve> SnakeSegmentation::runSegmentation(int iterations) {
    contour = runSegmentation(contour, iterations);
    return contour;
}
float SnakeSegmentation::getImageAt(const Vector3 &p) const { return field->getImage(p); }
Vector3 SnakeSegmentation::getGradientImageAt(const Vector3 &p) const { return field->getGradient(p); }
Vector3 SnakeSegmentation::computeEnergyGradient(std::shared_ptr<Curve> c, int i, bool) {
    auto copy = std::shared_ptr<Curve>(c->clone());
    Vector3 p = c->get(i), g;
    for (int axis = 0; axis < 2; ++axis) {
        Vector3 d(axis == 0 ? .01f : 0, axis == 1 ? .01f : 0);
        copy->setPoint(i, p + d);
        float a = energy(*copy);
        copy->setPoint(i, p - d);
        float b = energy(*copy);
        copy->setPoint(i, p);
        if (axis == 0)
            g.x() = (a - b) / .02f;
        else
            g.y() = (a - b) / .02f;
    }
    return g;
}
// Legacy diagnostic entry points now expose components of the defined energy.
Vector3 SnakeSegmentation::computeInternalEnergyGradient(std::shared_ptr<Curve> c, int i, bool b) const {
    auto p = *params;
    p.imageCost = p.lengthCost = p.areaCost = p.positionCost = p.slopeCost = 0;
    auto s = *this;
    s.params = &p;
    return s.computeEnergyGradient(c, i, b);
}
Vector3 SnakeSegmentation::computeExternalEnergyGradient(std::shared_ptr<Curve> c, int i) const {
    auto p = *params;
    p.curvatureCost = p.connectivityCost = p.lengthCost = p.areaCost = p.positionCost = p.slopeCost = 0;
    auto s = *this;
    s.params = &p;
    return s.computeEnergyGradient(c, i);
}
Vector3 SnakeSegmentation::computeShapeEnergyGradient(std::shared_ptr<Curve> c, int i, bool b) const {
    auto p = *params;
    p.curvatureCost = p.connectivityCost = p.imageCost = p.positionCost = p.slopeCost = 0;
    auto s = *this;
    s.params = &p;
    return s.computeEnergyGradient(c, i, b);
}
Vector3 SnakeSegmentation::computeGradientEnergyGradient(std::shared_ptr<Curve> c, int i) const {
    auto p = *params;
    p.curvatureCost = p.connectivityCost = p.imageCost = p.lengthCost = p.areaCost = p.positionCost = 0;
    auto s = *this;
    s.params = &p;
    return s.computeEnergyGradient(c, i);
}
std::function<Vector3(const Vector3 &)>
gradientFromFieldFunction(const std::function<float(const Vector3 &)> &f) {
    return [f](const Vector3 &p) {
        return Vector3(f(p + Vector3(.5f, 0)) - f(p - Vector3(.5f, 0)),
                       f(p + Vector3(0, .5f)) - f(p - Vector3(0, .5f)));
    };
}
