#ifndef PHYSICS_PROJECTILE_CONTACT_H
#define PHYSICS_PROJECTILE_CONTACT_H

#include "items/hit_registration.h"
#include "math/real_math.h"
#include "physics/collision_bsp.h"
#include "physics/collision_models.h"

namespace hit_registration
{
    // A player can move over the tip between two projectile updates. The
    // ordinary ray then starts in solid and sees only an exit. Prove that the
    // tip is inside the very same node whose entry surface we recover. A
    // displaced near miss, a different limb, or a surface entirely behind
    // the bullet must not turn into a hit.
    inline bool embedded_contact(const collision_model_instance *instance, unsigned long flags,
        const real_point3d *tip, const real_vector3d *step, collision_model_test_vector_result *hit)
    {
        real_vector3d direction = *step;
        if (!(normalize3d(&direction) > 0.0f))
            return false;

        real_point3d start;
        point_from_line3d(tip, &direction, -lookback, &start);

        bool found = false;
        float nearest = 1.0f;
        collision_model_bsp_iterator it;
        collision_model_bsp_iterator_new(&it, instance->model, instance->collision_model, instance->region_permutations);
        while (collision_model_bsp_iterator_next(&it))
        {
            const unsigned long node = it.index & 255;
            const real_matrix4x3 *matrix = &instance->node_matrices[node];
            real_point3d local_tip;
            matrix4x3_inverse_transform_point(matrix, tip, &local_tip);
            if (bsp3d_test_point((const bsp3d *)it.bsp, 0, &local_tip) != -1)
                continue;

            real_point3d local_start;
            real_vector3d local_segment;
            matrix4x3_inverse_transform_point(matrix, &start, &local_start);
            vector_from_points3d(&local_start, &local_tip, &local_segment);
            // The BSP uses strict t < limit. Let it visit the endpoint even
            // when the plane calculation rounds to t == 1. Accept only entries
            // at or before the already-solid tip, within float roundoff.
            const float traversal_scale = 1.0001f;
            scale_vector3d(&local_segment, traversal_scale, &local_segment);
            collision_bsp_test_vector_result candidate = {};
            if (!collision_bsp_test_vector(flags, (const collision_bsp *)it.bsp, 0, 0, 0,
                    &local_start, &local_segment, nearest, &candidate) ||
                candidate.fraction * traversal_scale > 1.000001f)
                continue;
            nearest = candidate.fraction;
            hit->bsp_result = candidate;
            hit->bsp_reference = it.index;
            hit->node_index = (short)node;
            hit->region_index = (short)(it.index >> 24);
            found = true;
        }
        // Report a contact now. Never rewind the projectile or grant it extra
        // travel. The caller still resolves ties, obstruction and materials.
        if (found)
            hit->bsp_result.fraction = 0.0f;
        return found;
    }
}

#endif
