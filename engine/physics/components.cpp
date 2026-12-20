#include "physics/components.h"

namespace nr::physics {

Result<void> nr_validate(const Collider& collider) {
    switch (collider.shape) {
    case Shape::Box:
        if (!(collider.half_extents.x > 0.f && collider.half_extents.y > 0.f &&
              collider.half_extents.z > 0.f)) {
            return fail("a box needs every half_extents above 0, got [{}, {}, {}]", collider.half_extents.x,
                        collider.half_extents.y, collider.half_extents.z);
        }
        break;
    case Shape::Sphere:
        if (!(collider.radius > 0.f)) {
            return fail("a sphere needs radius above 0, got {}", collider.radius);
        }
        break;
    case Shape::Capsule:
        if (!(collider.radius > 0.f && collider.half_height > 0.f)) {
            return fail("a capsule needs radius and half_height above 0, got {} and {}", collider.radius,
                        collider.half_height);
        }
        break;
    }
    return {};
}

Result<void> nr_validate(const RigidBody& body) {
    if (!(body.mass >= 0.f)) {
        return fail("mass must be 0 (from the shape) or more, got {}", body.mass);
    }
    if (!(body.friction >= 0.f)) {
        return fail("friction must be 0 or more, got {}", body.friction);
    }
    if (!(body.restitution >= 0.f && body.restitution <= 1.f)) {
        return fail("restitution must be between 0 and 1, got {}", body.restitution);
    }
    if (body.motion == Motion::Static && body.layer != Layer::Default && body.layer != Layer::Sensor) {
        return fail("a static body is in layer default or sensor");
    }
    return {};
}

} // namespace nr::physics
