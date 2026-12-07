#include "Contour.h"
#include <numeric>
#include <map>
#include <stdexcept>
#include "Utils/Collisions.h"
#include "Utils/Utils.h"

Contour::Contour()
    : Contour(std::vector<Vector3>())
{

}

Contour::Contour(std::vector<Vector3> points)
    : Contour(Polyline(points))
{

}

Contour::Contour(const Curve& path)
{
    this->curve = std::shared_ptr<Curve>(path.clone());
    curve->close();
}
Contour::Contour(Curve* path)
{
    this->curve = std::shared_ptr<Curve>(path);
    curve->close();
}
Contour::Contour(std::shared_ptr<Curve> path)
{
    this->curve = path;
    curve->close();
}

Contour::~Contour()
{
    // std::cout << "~Contour" << std::endl;
}

Contour& Contour::translate(const Vector3& translation)
{
    curve->translate(translation);
    return *this;
}

bool Contour::contains(const Vector3& pos, bool useNativeShape) const
{
    auto points = this->curve->getPath(200);
    return Collision::pointInPolygon(pos, points);
    /*
    std::vector<Vector3> pointsUsed;
    if (useNativeShape) {
        pointsUsed = points;
//        if (!points.empty())
//            pointsUsed.insert(pointsUsed.end(), points.front());
    } else {
        pointsUsed = this->getPath(200);
    }
    return Collision::pointInPolygon(pos, pointsUsed);
    */
}

bool Contour::containsXY(const Vector3 &pos, bool useNativeShape, int increaseAccuracy) const
{
    if(!curve) return false;
    const auto points=dynamic_cast<const Polyline*>(curve.get()) ? curve->getPath() : curve->getPath(200);
    return RegionQuadrature::contains(points,pos);

}

float Contour::estimateDistanceFrom(const Vector3& pos) const
{
    float dist = curve->estimateDistanceFrom(pos);
    // float dist = /*BSpline(this->closedPath()).*/CatmullRomSpline::estimateDistanceFrom(pos);
    return dist * (contains(pos, false) ? -1.f : 1.f); // Negative distance if it's currently inside
}

float Contour::estimateSignedDistanceFrom(const Vector3& pos) const
{
    return this->estimateDistanceFrom(pos);
    // return /*BSpline(this->closedPath()).*/CatmullRomSpline::estimateSignedDistanceFrom(pos);
}

float Contour::computeArea() const
{
    return std::abs(this->computeSignedArea());
}

float Contour::computeSignedArea() const
{
    float area = 0;
    auto points = this->curve->getPath(this->curve->numPoints() * 3);
    for (size_t i = 1; i < points.size() + 1; i++){
        area += points[i % points.size()].x() * (points[(i+1) % points.size()].y() - points[(i-1) % points.size()].y());
    }
    return area / 2.f;
}

Vector3 Contour::centroid() const
{
    /*Vector3 centroid;
    float totalArea = 0;
    const auto points = curve->getPath();
    for (int i = 0; i < points.size(); i++) {
        int j = (i + 1) % (points.size());
        int k = (i - 1 + points.size()) % (points.size());

        float triangleArea = 0.5f * (points[i] - points[j]).cross(points[i] - points[k]).norm();
        centroid += triangleArea * points[i];
        totalArea += triangleArea;
    }
    return centroid / totalArea;*/
    Vector3 centroid;
    const auto points = curve->getPath();
    for (size_t i = 0; i < points.size(); i++) {
        const auto& p0 = curve->get(i);
        const auto& p1 = curve->get(i+1);
        centroid += Vector3(p0.x() + p1.x(), p0.y() + p1.y()) * (p0.x() * p1.y() - p1.x() * p0.y());
    }
    return (centroid / (6.f * computeArea())) + Vector3(0, 0, points[0].z());
}

int getIndex(int index, size_t size) {
    return (index + size) % size;
}
int markEntriesExits(std::vector<ClipVertex*>& poly, bool currentlyInside, int shapeID) {
    int firstIntersectionIndex = -1;
    for (size_t i = 0; i < poly.size(); i++) {
        poly[i]->shapeID = shapeID;
        poly[i]->index = i;
        poly[i]->prev = poly[getIndex(i - 1, poly.size())];
        poly[i]->next = poly[getIndex(i + 1, poly.size())];

        int id0 = i;
        int id1 = getIndex(i + 1, poly.size());
        auto& p0 = poly[id0];
        auto& p1 = poly[id1];

        if (p0->neighbor && firstIntersectionIndex < 0) {
            firstIntersectionIndex = p0->index;
        }

        if (p0->neighbor && p1->neighbor) {
            // Both are on the intersection, one is entry, the other is exit
            p0->isEntry = !currentlyInside;
            p0->isExit = currentlyInside;
            currentlyInside = !currentlyInside;
        } else if (p0->neighbor && !p1->neighbor) {
            // One intersection, change "isInside"
            p0->isEntry = !currentlyInside;
            p0->isExit = currentlyInside;
            currentlyInside = !currentlyInside;
        } else if (!p0->neighbor && p1->neighbor) {
            // One intersection, change "isInside"
            p0->isInside = currentlyInside;
//            currentlyInside = !currentlyInside;
        } else {
            // Completly inside or outside
            p0->isInside = currentlyInside;
        }
    }
    return firstIntersectionIndex;
}
/*
Contour Contour::intersect(Contour other)
{
    std::vector<std::vector<Vector3>> result;

    Contour polyShape = *this;
    polyShape = polyShape.removeDuplicates();
    Contour clipShape = other;
    other = other.removeDuplicates();

    std::vector<ClipVertex*> poly, clip;
    for (size_t i = 0; i < polyShape.points.size(); i++) poly.push_back(new ClipVertex(polyShape.points[i]));
    for (size_t i = 0; i < clipShape.points.size(); i++) clip.push_back(new ClipVertex(clipShape.points[i]));

    bool foundIntersection = false;

    for (size_t i = 0; i < poly.size(); i++) {
        auto& A = poly[i];
        auto& B = poly[getIndex(i + 1, poly.size())];

        for (size_t j = 0; j < clip.size(); j++) {
            auto& C = clip[j];
            auto& D = clip[getIndex(j + 1, clip.size())];

            Vector3 intersection = Collision::intersectionBetweenTwoSegments(A->coord, B->coord, C->coord, D->coord);
            if (intersection.isValid()) {
                foundIntersection = true;

                poly.insert(poly.begin() + i + 1, new ClipVertex(intersection));
                clip.insert(clip.begin() + j + 1, new ClipVertex(intersection));

                poly[i + 1]->neighbor = clip[j + 1];
                clip[j + 1]->neighbor = poly[i + 1];

                j++;
                i++;
            }
        }
    }

    /// TODO : There is a special case where P0 is on an intersection...
    bool currentlyInside = clipShape.contains(poly[0]->coord);

    if (!foundIntersection) {
        // Shape is completely inside or outside
        if (currentlyInside) {
            // Poly is inside
            return polyShape;
        } else {
            if (polyShape.contains(clip[0]->coord)) {
                // Clipping shape is inside
                return clipShape;
            } else {
                // No intersection
                return Contour();
            }
        }
    } else {
        int firstIntersectionIndex = markEntriesExits(poly, clipShape.contains(poly[0]->coord), 0);
        markEntriesExits(clip, polyShape.contains(clip[0]->coord), 1);

        std::vector<Vector3> resultingShape;
        auto& firstVertex = poly[firstIntersectionIndex];
        auto current = firstVertex;
//        resultingShape.push_back(firstVertex.coord);
        while (true) {
            resultingShape.push_back(current->coord);
            if ((current->shapeID == 0 && current->isEntry) || (current->shapeID == 1 && current->isExit)) {
                current = current->next;
            } else if ((current->shapeID == 0 && current->isExit) || (current->shapeID == 1 && current->isEntry)) {
                current = current->neighbor->next;
            } else {
                current = current->next;
            }
            // If we're back to the start, end the loop
            if ((current->shapeID == 0 && current->index == firstIntersectionIndex) ||
                    (current->shapeID == 1 && current->neighbor && current->neighbor->index == firstIntersectionIndex))
                break;
        }

        return Contour(resultingShape);
    }
}
*/
Vector3 Contour::planeNormal() const
{
    Vector3 normal;
    /*int numberOfSamples = 10;
    for (int i = 0; i < numberOfSamples; i++) {
        float t = i / (float)(numberOfSamples);
        Vector3 binormal = this->curve->getBinormal(t);
        if (binormal.isValid())
            normal += binormal;
    }*/
    const auto& points = curve->getPath();
    for (int i = 0; i < points.size() - 2; i++) {
        Vector3 n = (points[i + 1] - points[i]).cross(points[i + 2] - points[i]);
        normal += n * sign(n.dot(normal));
    }
    return normal.normalize();
}

std::vector<Vector3> Contour::randomPointsInside(int numberOfPoints)
{
    if(!curve || numberOfPoints<=0)return {};
    const auto points=curve->getPath();
    if(points.size()<3)return {};
    Vector3 normal;
    for(size_t i=1;i+1<points.size();++i)normal+=(points[i]-points[0]).cross(points[i+1]-points[0]);
    if(normal.norm2()<1e-16f)return {};
    normal.normalize();
    const int axis=std::abs(normal.x())>std::abs(normal.y()) ? (std::abs(normal.x())>std::abs(normal.z())?0:2) : (std::abs(normal.y())>std::abs(normal.z())?1:2);
    std::vector<Vector3> projected;
    for(const auto& p:points){
        if(!p.isValid() || std::abs((p-points[0]).dot(normal))>1e-4f*std::max(1.f,(p-points[0]).norm()))return {};
        projected.push_back(axis==0?Vector3(p.y(),p.z()):axis==1?Vector3(p.x(),p.z()):p.xy());
    }
    std::vector<std::array<size_t,3>> triangles;
    if(!RegionQuadrature::triangulate(projected,triangles))return {};
    std::vector<double> cumulative;double total=0;
    for(const auto& t:triangles){total+=(points[t[1]]-points[t[0]]).cross(points[t[2]]-points[t[0]]).norm()*.5;cumulative.push_back(total);}
    std::vector<Vector3> result;result.reserve(numberOfPoints);
    for(int i=0;i<numberOfPoints;++i){
        const auto selected=std::lower_bound(cumulative.begin(),cumulative.end(),random_gen::generate()*total)-cumulative.begin();
        const auto& t=triangles[std::min<size_t>(selected,triangles.size()-1)];
        result.push_back(randomPointInTriangle(points[t[0]],points[t[1]],points[t[2]]));
    }
    return result;
}

Contour __sub_merge(Contour self, Contour other)
{
    std::vector<Vector3> resultingShape;

    Contour polyShape = self;
    polyShape = polyShape.removeDuplicates();
    Contour clipShape = other;
    clipShape = clipShape.removeDuplicates();

    std::vector<ClipVertex*> poly, clip;

    const auto polyPoints = polyShape.curve->getPath();
    const auto clipPoints = clipShape.curve->getPath();

    poly.reserve((polyPoints.size() + clipPoints.size()) * 4);
    clip.reserve((polyPoints.size() + clipPoints.size()) * 4);
    for (size_t i = 0; i < polyPoints.size(); i++) poly.push_back(new ClipVertex(polyPoints[i]));
    for (size_t i = 0; i < clipPoints.size(); i++) clip.push_back(new ClipVertex(clipPoints[i]));

    bool foundIntersection = false;

    for (size_t i = 0; i < poly.size(); i++) {
        auto& A = poly[i];
        auto& B = poly[getIndex(i + 1, poly.size())];

        for (size_t j = 0; j < clip.size(); j++) {
            auto& C = clip[j];
            auto& D = clip[getIndex(j + 1, clip.size())];
            if ((D->coord - C->coord).norm2() < 0.00001)
                continue;

            if (A->coord == C->coord) {
                poly[getIndex(i, poly.size())]->neighbor = clip[getIndex(j, clip.size())];
                clip[getIndex(j, clip.size())]->neighbor = poly[getIndex(i, poly.size())];
                foundIntersection = true;
            } else if (A->coord == D->coord) {
                poly[getIndex(i, poly.size())]->neighbor = clip[getIndex(j+1, clip.size())];
                clip[getIndex(j+1, clip.size())]->neighbor = poly[getIndex(i, poly.size())];
                foundIntersection = true;
            } else if (B->coord == C->coord) {
                poly[getIndex(i+1, poly.size())]->neighbor = clip[getIndex(j, clip.size())];
                clip[getIndex(j, clip.size())]->neighbor = poly[getIndex(i+1, poly.size())];
                foundIntersection = true;
            } else if (B->coord == D->coord) {
                poly[getIndex(i+1, poly.size())]->neighbor = clip[getIndex(j+1, clip.size())];
                clip[getIndex(j+1, clip.size())]->neighbor = poly[getIndex(i+1, poly.size())];
                foundIntersection = true;
            } else {

                Vector3 intersection = Collision::intersectionBetweenTwoSegments(A->coord, B->coord, C->coord, D->coord);
                if (intersection.isValid()) {
                    foundIntersection = true;

                    int ii = i;
                    int jj = j;
                    if (intersection == A->coord) {}
                    else if (intersection == B->coord) { ii++; }
                    else {
                        poly.insert(poly.begin() + i + 1, new ClipVertex(intersection));
                        ii ++;
                    }
                    if (intersection == C->coord) {}
                    else if (intersection == D->coord) { jj++; }
                    else {
                        clip.insert(clip.begin() + j + 1, new ClipVertex(intersection));
                        jj ++;
                    }

                    poly[ii]->neighbor = clip[jj];
                    clip[jj]->neighbor = poly[ii];

                    j++;
                    i++;
                }
            }
        }
    }

    /// TODO : There is a special case where P0 is on an intersection...
    bool currentlyInside = clipShape.contains(poly[0]->coord);

    if (!foundIntersection) {
        // Shape is completely inside or outside
        if (currentlyInside) {
            // Poly is inside
            return polyShape;
        } else {
            if (polyShape.contains(clip[0]->coord)) {
                // Clipping shape is inside
                return clipShape;
            } else {
                // No intersection
                return Contour();
            }
        }
    } else {
        int firstIntersectionIndex = getIndex(markEntriesExits(poly, clipShape.contains(poly[0]->coord), 0) - 1, poly.size());
        markEntriesExits(clip, polyShape.contains(clip[0]->coord), 1);

        auto& firstVertex = poly[firstIntersectionIndex];
        auto current = firstVertex;
//        resultingShape.push_back(firstVertex.coord);
        while (true) {
            resultingShape.push_back(current->coord);
            if (!current->neighbor) {
                current = current->next;
            } else {
                current = current->neighbor->next;
            }

            // If we're back to the start, end the loop
            if ((current->shapeID == 0 && current->index == firstIntersectionIndex) ||
                    (current->shapeID == 1 && current->neighbor && current->neighbor->index == firstIntersectionIndex))
                break;
        }

        return Contour(resultingShape).removeDuplicates();
    }
}

Contour Contour::merge(Contour other) {
    if (other.curve->empty()) return *this;
    else if (curve->empty()) return other;
    auto res1 = __sub_merge(*this, other);
    auto res2 = __sub_merge(*this, other.curve->reverseVertices());
    return (res1.computeArea() > res2.computeArea() ? res1 : res2);
}

Contour& Contour::resamplePoints(int newNbPoints)
{
    /*CatmullRomSpline::resamplePoints(newNbPoints);
    if (points.size() > 0) {
        points.pop_back(); // Remove last point (as it should be also the first one)
    }*/
    this->curve->resamplePoints(newNbPoints);
    return *this;
}

Contour& Contour::setPoint(int i, const Vector3 &newPos)
{
    // CatmullRomSpline::setPoint(i, newPos);
    curve->setPoint(i, newPos);
    return *this;
}

Polyline Contour::computeConvexHull() const
{
    auto points = curve->getPath();
    if (points.empty()) return Polyline();
    // Graham scan's algorithm
    std::vector<Vector3> stack;
    Vector3 start = points[0];
    // Get point with lowest Y (and lowest X in case of tie)
    for (size_t i = 0; i < points.size(); i++) {
        Vector3 p = points[i];
        if (p.y() < start.y() || (p.y() == start.y() && p.x() < start.x())) {
            start = p;
        }
    }
    // Sort points by the minimum angle from the "starting point"
    std::map<float, Vector3> points_angle;
    for (size_t i = 0; i < points.size(); i++) {
        Vector3 dir = (points[i] - start).normalize();
        if (dir == Vector3()) continue; // Ignore the starting point
        float angle = -dir.x(); // Sort from "most right" to "more left"
        if (points_angle.count(angle) == 0 || ((points_angle[angle] - start).norm2() < (points[i] - start).norm2())) {
            points_angle[angle] = points[i];
        }
    }
    // Add the starting point on the stack
    stack.push_back(start);
    // Iterate over all the points:
    while (points_angle.begin() != points_angle.end()) {
        // Remove the points from the stack if they create a "left turn"
        // This can be checked if the Z component of (P1-P0).cross(P2-P0) <= 0
        // With P0 the current point, P1 the top of stack and P2 the second top
        while(stack.size() > 1 && ((stack[stack.size() - 1] - stack[stack.size() - 2]).cross((points_angle.begin()->second - stack[stack.size() - 2])).z() <= 0)) {
            stack.pop_back();
        }
        // Add the point at the end of the stack
        stack.push_back(points_angle.begin()->second);
        points_angle.erase(points_angle.begin());
    }
    return Polyline(stack);
}

std::vector<Vector3> Contour::circle(float radius, const Vector3 &center, int nbPoints)
{
    std::vector<Vector3> points;
    for (int i = 0; i < nbPoints; i++) {
        float angle = (float(i) * 2.f * M_PI) / float(nbPoints);
        points.push_back(Vector3(std::cos(angle) * radius, std::sin(angle) * radius, 0) + center);
    }
    return points;
}


Contour Contour::grow(float increase)
{
    Contour copy(curve->clone());
    std::vector<Vector3> newPoints = copy.removeDuplicates().curve->getPath();
    float previousArea = copy.computeArea();
    const auto points = copy.curve->getPath();
    Vector3 normal = copy.planeNormal();
    std::vector<Vector3> displacement(points.size());

    for (size_t i = 0; i < points.size(); i++) {
        float t = float(i) / float(curve->numSegments());
        displacement[i] = curve->getNormal(t, normal) * increase;
    }
    for (size_t i = 0; i < points.size(); i++) {
        std::cout << i << " " << displacement[i] << std::endl;
        copy.curve->setPoint(i, copy.curve->get(i) + displacement[i]);
    }
    if (sign(copy.computeArea() - previousArea) != sign(increase)) {
        // Made an error in the direction, need to rectify
        for (size_t i = 0; i < points.size(); i++) {
            copy.curve->setPoint(i, copy.curve->get(i) - 2.f * displacement[i]);
        }
    }
    // Vector3 mid = (copy.curve->get(0) + copy.curve->get(-1)) * .5f;
    // copy.curve->setPoint(0, mid);
    // copy.curve->setPoint(-1, mid);
    return copy;
}

Contour Contour::shrink(float decrease)
{
    return this->grow(-decrease);
}

Contour& Contour::removeDuplicates()
{
    curve->removeDuplicates();
    return *this;
    /*
    CatmullRomSpline::removeDuplicates();
    std::vector<Vector3> foundPattern;
    for (size_t i = 0; i < points.size(); i++) {
        for (size_t j = i + 1; j < points.size(); j++) {
            if (points[i] == points[j]) {
                points.erase(points.begin() + j, points.end());
                break;
            }
        }
        if (i < 3)
            foundPattern.push_back(points[i]);
        else {
            if (points[i] == foundPattern[0]) {
                size_t ii;
                for (ii = i; ii < points.size(); ii++) {
                    int patternIndex = (ii - i) % foundPattern.size();
                    if (points[ii] != foundPattern[patternIndex]) {
                        break;
                    }
                }
                if (ii - i > 1) {
                    // This will ignore the last checked vertex. If you want to continue exactly, substract 1 to the distance.
                    i = std ::distance(points.begin(), points.erase(points.begin() + i, points.begin() + ii));
                }
            }
        }
    }
    if (points.size() > 1 && (points[0] - points.back()).norm2() < 0.01) {
        points.pop_back();
        this->closed = true;
    }
    return *this;
    */
}

std::vector<Vector3> Contour::closedPath() const
{
    /*std::vector<Vector3> res = points;
    if (!points.empty())
        res.push_back(points[0]);
    return res;
    */
    return curve->getPath();
}




std::vector<float> computeGreenCoordinates(const Vector3& p, const Contour& polygon) {
    auto vertices = polygon.curve->getPath();
    size_t n = vertices.size();
    std::vector<float> weights(n, 0.0);
    std::vector<float> tans(n, 0.0);

    for (size_t i = 0; i < n; i++) {
        Vector3 v1 = vertices[i] - p;
        Vector3 v2 = vertices[(i + 1) % n] - p;

        float dist1 = v1.magnitude();
        float dist2 = v2.magnitude();

        // Avoid division by zero by ensuring no zero-length vectors
        if (dist1 == 0 || dist2 == 0) return {};

        float cosine = v1.dot(v2) / (dist1 * dist2);
        float sine = v1.cross(v2).norm() / (dist1 * dist2);

        // Calculate tan of half the angle between v1 and v2
        float angle = atan2(sine, cosine);
        tans[i] = tan(angle / 2);
    }

    float totalWeight = 0.0;
    for (size_t i = 0; i < n; i++) {
        size_t prev = (i + n - 1) % n;
        float weight = (tans[prev] + tans[i]) / (vertices[i] - p).magnitude();
        weights[i] = weight;
        totalWeight += weight;
    }

    // Normalize weights
    for (float& weight : weights) {
        weight /= totalWeight;
    }

    return weights;

    /*std::vector<float> greenCoords;

    for (size_t i = 0; i < polygon.size(); i ++) {
        const Vector3& a = polygon[i];
        const Vector3& b = polygon[i + 1];
        const Vector3& c = polygon[i + 2];

        // Check if the point is inside the triangle formed by a, b, and c
        if (Collision::pointInPolygon(p, {a, b, c})) {
            // Compute the barycentric coordinates of the point with respect to triangle abc
            Vector3 v0 = c - a;
            Vector3 v1 = b - a;
            Vector3 v2 = p - a;

            float dot00 = v0.dot(v0);
            float dot01 = v0.dot(v1);
            float dot02 = v0.dot(v2);
            float dot11 = v1.dot(v1);
            float dot12 = v1.dot(v2);

            float invDenom = 1.0f / (dot00 * dot11 - dot01 * dot01);
            float u = (dot11 * dot02 - dot01 * dot12) * invDenom;
            float v = (dot00 * dot12 - dot01 * dot02) * invDenom;
            float w = 1.0f - u - v;

            // Store the barycentric coordinates
            greenCoords.push_back(w);
            greenCoords.push_back(v);
            greenCoords.push_back(u);

            // Assuming the polygon is simple, return the green coordinates once found
            // return greenCoords;
        } else {
            greenCoords.push_back(0);
            greenCoords.push_back(0);
            greenCoords.push_back(0);
        }
    }

    // Point is outside the polygon
    return greenCoords;*/
}

Vector3 computePointFromGreenCoordinates(const std::vector<float>& greenCoords, const Contour& polygon) {
    const auto& vertices = polygon.curve->getPath();
    const auto& weights = greenCoords;
    Vector3 p;
    for (size_t i = 0; i < vertices.size(); i++) {
        p.x() += vertices[i].x() * weights[i];
        p.y() += vertices[i].y() * weights[i];
    }
    return p;

    /*
    Vector3 p(0.0, 0.0, 0.0); // Initialize point P

    // Interpolate the position of the point based on the barycentric coordinates
    for (size_t i = 0; i < polygon.size(); i ++) {
        const Vector3& a = polygon[i];
        const Vector3& b = polygon[i + 1];
        const Vector3& c = polygon[i + 2];

        // Extract barycentric coordinates for triangle abc
        float u = greenCoords[i];
        float v = greenCoords[i + 1];
        float w = greenCoords[i + 2];

        // Compute the interpolated position of the point P using barycentric coordinates
        p += (u * a + v * b + w * c);
    }

    return p;*/
}

Vector3 randomPointInTriangle(const Vector3 &A, const Vector3 &B, const Vector3 &C)
{
    float s = random_gen::generate();
    float t = random_gen::generate();

    return A + (s + t <= 1 ? s * (B - A) + t * (C - A) : (1 - s) * (B - A) + (1 - t) * (C - A));
}


namespace {
double regionCross(const Vector3& a, const Vector3& b, const Vector3& c) {
    return (double(b.x())-a.x())*(double(c.y())-a.y()) - (double(b.y())-a.y())*(double(c.x())-a.x());
}
double regionArea(const std::vector<Vector3>& points) {
    double sum=0;
    for(size_t i=1;i+1<points.size();++i) sum+=regionCross(points[0],points[i],points[i+1]);
    return sum*.5;
}
double regionScale(const std::vector<Vector3>& points) {
    if(points.empty()) return 1;
    double xmin=points[0].x(),xmax=xmin,ymin=points[0].y(),ymax=ymin;
    for(const auto& p:points){xmin=std::min(xmin,double(p.x()));xmax=std::max(xmax,double(p.x()));ymin=std::min(ymin,double(p.y()));ymax=std::max(ymax,double(p.y()));}
    return std::max({1.0,xmax-xmin,ymax-ymin});
}
bool regionOnSegment(const Vector3& a,const Vector3& b,const Vector3& p,double epsilon) {
    return std::abs(regionCross(a,b,p))<=epsilon &&
        double(p.x())>=std::min(a.x(),b.x())-epsilon && double(p.x())<=std::max(a.x(),b.x())+epsilon &&
        double(p.y())>=std::min(a.y(),b.y())-epsilon && double(p.y())<=std::max(a.y(),b.y())+epsilon;
}
Vector3 regionPosition(const std::vector<Vector3>& vertices,const std::array<size_t,3>& ids,const Vector3& bary) {
    return vertices[ids[0]]*bary.x()+vertices[ids[1]]*bary.y()+vertices[ids[2]]*bary.z();
}
}

bool RegionQuadrature::validBoundary(const std::vector<Vector3>& points) {
    if(points.size()<3) return false;
    for(const auto& p:points) if(!p.isValid()) return false;
    const double scale=regionScale(points), epsilon=1e-10*scale*scale;
    if(std::abs(regionArea(points))<=epsilon) return false;
    for(size_t i=0;i<points.size();++i) {
        const auto& a=points[i];const auto& b=points[(i+1)%points.size()];
        if((a-b).xy().norm2()<=1e-16*scale*scale) return false;
        for(size_t j=i+1;j<points.size();++j) {
            if(j==i+1 || (i==0 && j+1==points.size())) continue;
            const auto& c=points[j];const auto& d=points[(j+1)%points.size()];
            const double abC=regionCross(a,b,c),abD=regionCross(a,b,d),cdA=regionCross(c,d,a),cdB=regionCross(c,d,b);
            if(((abC>epsilon && abD<-epsilon)||(abC<-epsilon && abD>epsilon)) &&
               ((cdA>epsilon && cdB<-epsilon)||(cdA<-epsilon && cdB>epsilon))) return false;
            if(regionOnSegment(a,b,c,epsilon)||regionOnSegment(a,b,d,epsilon)||
               regionOnSegment(c,d,a,epsilon)||regionOnSegment(c,d,b,epsilon)) return false;
        }
    }
    return true;
}

bool RegionQuadrature::contains(const std::vector<Vector3>& points,const Vector3& p) {
    if(points.size()<3 || !p.isValid()) return false;
    const double epsilon=1e-10*regionScale(points)*regionScale(points);
    bool inside=false;
    for(size_t i=0,j=points.size()-1;i<points.size();j=i++) {
        const auto& a=points[j];const auto& b=points[i];
        if(regionOnSegment(a,b,p,epsilon)) return true;
        if((a.y()>p.y())!=(b.y()>p.y()) && double(p.x())<double(a.x())+(double(p.y())-a.y())*(double(b.x())-a.x())/(double(b.y())-a.y())) inside=!inside;
    }
    return inside;
}

bool RegionQuadrature::triangulate(const std::vector<Vector3>& points,std::vector<std::array<size_t,3>>& result) {
    result.clear();
    if(!validBoundary(points)) return false;
    const double signedArea=regionArea(points), sign=signedArea>0?1:-1;
    const double epsilon=1e-10*regionScale(points)*regionScale(points);
    std::vector<size_t> ring(points.size());std::iota(ring.begin(),ring.end(),0);
    while(ring.size()>3) {
        bool clipped=false;
        for(size_t k=0;k<ring.size();++k) {
            const size_t a=ring[(k+ring.size()-1)%ring.size()],b=ring[k],c=ring[(k+1)%ring.size()];
            if(sign*regionCross(points[a],points[b],points[c])<=epsilon) continue;
            bool occupied=false;
            for(const auto id:ring) if(id!=a && id!=b && id!=c &&
                sign*regionCross(points[a],points[b],points[id])>=-epsilon &&
                sign*regionCross(points[b],points[c],points[id])>=-epsilon &&
                sign*regionCross(points[c],points[a],points[id])>=-epsilon) {occupied=true;break;}
            if(occupied) continue;
            result.push_back({a,b,c});ring.erase(ring.begin()+k);clipped=true;break;
        }
        if(!clipped) {
            // Collinear contour controls remain in the cage; a later bend at an
            // omitted collinear face triggers retriangulation through area checks.
            for(size_t k=0;k<ring.size();++k) if(std::abs(regionCross(points[ring[(k+ring.size()-1)%ring.size()]],points[ring[k]],points[ring[(k+1)%ring.size()]]))<=epsilon) {
                ring.erase(ring.begin()+k);clipped=true;break;
            }
            if(!clipped) {result.clear();return false;}
        }
    }
    if(ring.size()==3 && sign*regionCross(points[ring[0]],points[ring[1]],points[ring[2]])>epsilon) result.push_back({ring[0],ring[1],ring[2]});
    double covered=0;for(const auto& t:result)covered+=std::abs(regionCross(points[t[0]],points[t[1]],points[t[2]]))*.5;
    if(result.empty() || std::abs(covered-std::abs(signedArea))>1e-7*std::max(1.0,covered)) {result.clear();return false;}
    return true;
}

RegionQuadrature RegionQuadrature::build(const std::vector<Vector3>& points,float resolution) {
    if(!std::isfinite(resolution)||resolution<=0)throw std::invalid_argument("Region evaluation spacing must be finite and positive");
    RegionQuadrature q;q.spacing=resolution;q.vertices=q.referenceVertices=points;
    if(!triangulate(points,q.triangles))return q;
    constexpr size_t budget=131072;
    struct Node {std::array<Vector3,3> bary;double fraction;int depth;};
    for(const auto& triangle:q.triangles) {
        std::vector<Node> nodes{{{Vector3(1,0,0),Vector3(0,1,0),Vector3(0,0,1)},1.0,0}};
        while(!nodes.empty()) {
            const Node n=nodes.back();nodes.pop_back();
            std::array<Vector3,3> p;for(int i=0;i<3;++i)p[i]=regionPosition(points,triangle,n.bary[i]);
            int edge=0;double longest=0;
            for(int i=0;i<3;++i){double length=(p[i]-p[(i+1)%3]).xy().norm2();if(length>longest){longest=length;edge=i;}}
            if(longest<=double(resolution)*resolution) {
                q.interior.push_back({triangle,(n.bary[0]+n.bary[1]+n.bary[2])/3.f,n.fraction,{ },0});
                if(q.interior.size()>budget)throw std::length_error("Region quadrature sample budget exceeded; increase evaluation spacing");
            } else {
                if(n.depth>=32)throw std::length_error("Region quadrature subdivision limit exceeded");
                const int a=edge,b=(edge+1)%3,c=(edge+2)%3;const auto mid=(n.bary[a]+n.bary[b])*.5f;
                nodes.push_back({{mid,n.bary[b],n.bary[c]},n.fraction*.5,n.depth+1});
                nodes.push_back({{n.bary[a],mid,n.bary[c]},n.fraction*.5,n.depth+1});
            }
        }
    }
    for(size_t i=0;i<points.size();++i) {
        const size_t j=(i+1)%points.size();const double length=(points[i]-points[j]).xy().norm();
        const double count=std::ceil(length/resolution);
        if(count>budget || count+q.boundary.size()>budget)throw std::length_error("Region boundary sample budget exceeded; increase evaluation spacing");
        const size_t n=std::max<size_t>(1,size_t(count));
        for(size_t k=0;k<n;++k){float t=(k+.5)/n;q.boundary.push_back({{i,j,j},Vector3(1-t,t,0),1.0/n,{},0});}
    }
    q.valid=q.restore();
    return q;
}

bool RegionQuadrature::restore() {
    valid=false;
    if(!std::isfinite(spacing)||spacing<=0 || vertices.size()!=referenceVertices.size() || !validBoundary(vertices) || triangles.empty() || interior.empty() || boundary.empty())return false;
    for(const auto& p:referenceVertices)if(!p.isValid())return false;
    const double signedArea=regionArea(vertices);area=std::abs(signedArea);perimeter=0;
    double covered=0;
    const double edgeEpsilon=1e-10*regionScale(vertices)*regionScale(vertices);
    std::map<std::array<size_t,3>,double> triangleFractions;
    for(const auto& t:triangles) {
        for(auto id:t)if(id>=vertices.size())return false;
        const double a=regionCross(vertices[t[0]],vertices[t[1]],vertices[t[2]])*.5;
        if(a*signedArea<=0 || !contains(vertices,(vertices[t[0]]+vertices[t[1]]+vertices[t[2]])/3.f) || !triangleFractions.emplace(t,0).second)return false;
        for(int edge=0;edge<3;++edge) {
            const auto& p=vertices[t[edge]];const auto& q=vertices[t[(edge+1)%3]];
            // An actual polygon edge is contained by definition. Re-testing its
            // rounded float midpoint with a ray cast can spuriously put it outside.
            const size_t from=t[edge],to=t[(edge+1)%3];
            if((from+1)%vertices.size()==to || (to+1)%vertices.size()==from)continue;
            if(!contains(vertices,(p+q)*.5f))return false;
            for(size_t i=0;i<vertices.size();++i) {
                const auto& r=vertices[i];const auto& s=vertices[(i+1)%vertices.size()];
                const double x=regionCross(p,q,r),y=regionCross(p,q,s),u=regionCross(r,s,p),v=regionCross(r,s,q);
                if(((x>edgeEpsilon&&y<-edgeEpsilon)||(x<-edgeEpsilon&&y>edgeEpsilon)) && ((u>edgeEpsilon&&v<-edgeEpsilon)||(u<-edgeEpsilon&&v>edgeEpsilon)))return false;
            }
        }
        covered+=std::abs(a);
    }
    if(std::abs(covered-area)>1e-6*std::max(1.0,area))return false;
    std::vector<double> edgeFractions(vertices.size(),0);
    for(auto& sample:interior) {
        auto found=triangleFractions.find(sample.indices);
        if(found==triangleFractions.end() || !sample.barycentric.isValid() ||
           sample.barycentric.minComp()<-1e-6 || std::abs((sample.barycentric.x()+sample.barycentric.y()+sample.barycentric.z())-1)>1e-5 || !std::isfinite(sample.fraction)||sample.fraction<=0)return false;
        found->second+=sample.fraction;
        sample.position=regionPosition(vertices,sample.indices,sample.barycentric);
        sample.weight=std::abs(regionCross(vertices[sample.indices[0]],vertices[sample.indices[1]],vertices[sample.indices[2]]))*.5*sample.fraction;
    }
    for(const auto& [t,f]:triangleFractions)if(std::abs(f-1)>1e-6)return false;
    for(size_t i=0;i<vertices.size();++i)perimeter+=(vertices[i]-vertices[(i+1)%vertices.size()]).xy().norm();
    for(auto& sample:boundary) {
        const auto& t=sample.indices;
        if(t[0]>=vertices.size() || t[1]!=(t[0]+1)%vertices.size() || t[2]!=t[1] || !sample.barycentric.isValid() ||
           sample.barycentric.minComp()<-1e-6 || std::abs(sample.barycentric.z())>1e-6 || std::abs((sample.barycentric.x()+sample.barycentric.y()+sample.barycentric.z())-1)>1e-5 || !std::isfinite(sample.fraction)||sample.fraction<=0)return false;
        edgeFractions[t[0]]+=sample.fraction;
        sample.position=regionPosition(vertices,t,sample.barycentric);
        sample.weight=(vertices[t[0]]-vertices[t[1]]).xy().norm()*sample.fraction;
    }
    for(double f:edgeFractions)if(std::abs(f-1)>1e-6)return false;
    valid=true;return true;
}

bool RegionQuadrature::transport(const std::vector<Vector3>& points) {
    if(!valid || points.size()!=vertices.size() || !validBoundary(points))return false;
    for(const auto& t:triangles) {
        if(regionCross(vertices[t[0]],vertices[t[1]],vertices[t[2]])*regionCross(points[t[0]],points[t[1]],points[t[2]])<=0)return false;
        for(int k=0;k<3;++k) {
            const double initial=(referenceVertices[t[k]]-referenceVertices[t[(k+1)%3]]).xy().norm2();
            const double next=(points[t[k]]-points[t[(k+1)%3]]).xy().norm2();
            if(next>initial*4 || next<initial*.25)return false;
        }
    }
    RegionQuadrature candidate=*this;candidate.vertices=points;
    if(!candidate.restore())return false;
    *this=std::move(candidate);return true;
}
