#include "render/passes.h"

#include <doctest/doctest.h>

#include <ostream>

using namespace nr;
using namespace nr::render;

namespace {

// What the barrier waits for; a use that no test expects when there is no barrier.
rhi::ImageUse waits(rhi::ImageUse& last, const rhi::ImageUse& next, bool overwrite) {
    return advance(last, next, overwrite).value_or(rhi::use::kPresent);
}

} // namespace

TEST_CASE("passes: barriers follow from how an image was used last") {
    rhi::ImageUse last;
    // Never used, and cleared: nothing to wait for, but the layout changes.
    rhi::ImageUse from = waits(last, rhi::use::kColorTarget, true);
    CHECK(from.stage == VK_PIPELINE_STAGE_2_NONE);
    CHECK(from.layout == VK_IMAGE_LAYOUT_UNDEFINED);

    // Drawn, then sampled: waits for the draw and keeps the contents.
    from = waits(last, rhi::use::kSampled, false);
    CHECK(from.access == rhi::use::kColorTarget.access);
    CHECK(from.layout == rhi::use::kColorTarget.layout);
    CHECK(last.layout == rhi::use::kSampled.layout);

    // Sampled again at the same stage: already covered. At another stage: not yet.
    CHECK_FALSE(advance(last, rhi::use::kSampled, false));
    rhi::ImageUse in_compute = rhi::use::kSampled;
    in_compute.stage = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
    CHECK(advance(last, in_compute, false));
    CHECK_FALSE(advance(last, rhi::use::kSampled, false));

    // The next frame clears it: the contents are dropped, but both readers must be done.
    from = waits(last, rhi::use::kColorTarget, true);
    CHECK(from.stage == (VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT));
    CHECK(from.layout == VK_IMAGE_LAYOUT_UNDEFINED);

    // Drawing twice in a row is ordered too.
    CHECK(advance(last, rhi::use::kColorTarget, false));
}
