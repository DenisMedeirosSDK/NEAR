// Skeletons and clips from the file to the pose.

#include "assets/cooked.h"
#include "assets/skeleton.h"
#include "cook/cook.h"
#include "cook/gltf.h"
#include "core/file.h"
#include "support/temp_dir.h"

#include <doctest/doctest.h>

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <format>
#include <initializer_list>
#include <ostream>
#include <string>
#include <string_view>
#include <vector>

using namespace nr;
using namespace nr::assets;

namespace {

const float kHalf = std::sqrt(0.5f); // sine and cosine of 45 degrees, half of a right angle

struct Bytes {
    std::vector<std::byte> bytes;

    template <class T>
    void add(std::initializer_list<T> values) {
        const auto* data = reinterpret_cast<const std::byte*>(values.begin());
        bytes.insert(bytes.end(), data, data + values.size() * sizeof(T));
    }
};

// An arm that points up, in an armature one meter above the ground: `base` at its foot and `tip` one meter
// above. The first vertex follows the base, the last the tip, and the one in the middle both. In `wave` the
// tip turns a quarter to the left in a second, and the base steps one meter forward at half of it.
struct Arm {
    int joint_count = 2;
    std::string interpolation = "LINEAR";
    std::string mesh_node = R"({"name":"skin","mesh":0,"skin":0})";
    float second_time = 1.f;

    Result<cook::ImportedModel> read(const TempDir& dir) const {
        Bytes bin;
        bin.add({0.f, 1.f, 0.f, 0.f, 2.f, 0.f, 0.f, 3.f, 0.f});                  // 0: positions
        bin.add<uint8_t>({0, 0, 0, 0, 0, 1, 0, 0, 1, 0, 0, 0});                  // 36: joints
        bin.add({1.f, 0.f, 0.f, 0.f, 0.5f, 0.5f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f}); // 48: weights
        bin.add({1.f, 0.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, -1.f, 0.f, 1.f}); // 96
        bin.add({1.f, 0.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 0.f, 1.f, 0.f, 0.f, -2.f, 0.f, 1.f});
        bin.add({0.f, second_time});                           // 224: times
        bin.add({0.f, 0.f, 0.f, 1.f, 0.f, 0.f, kHalf, kHalf}); // 232: turns
        bin.add({0.f, 0.5f});                                  // 264: times
        bin.add({0.f, 0.f, 0.f, 0.f, 0.f, -1.f});              // 272: places
        REQUIRE(write_atomic(dir / "arm.bin", bin.bytes));
        std::string joints = "2";
        std::string more;
        for (int i = 1; i < joint_count; ++i) {
            joints += std::format(",{}", i + 2);
            more += std::format(R"(,{{"name":"j{}"{}}})", i,
                                i + 1 < joint_count ? std::format(R"(,"children":[{}])", i + 3) : "");
        }
        if (joint_count == 2) {
            more = R"(,{"name":"tip","translation":[0,1,0]})";
        }
        const std::string text = std::format(
            R"({{"asset":{{"version":"2.0"}},"scene":0,"scenes":[{{"nodes":[0,1]}}],
            "nodes":[{},{{"name":"armature","translation":[0,1,0],"children":[2]}},
                     {{"name":"base","children":[3]}}{}],
            "meshes":[{{"name":"arm","primitives":[{{"attributes":{{"POSITION":0,"JOINTS_0":1,"WEIGHTS_0":2}}}}]}}],
            "skins":[{{"joints":[{}]{}}}],
            "animations":[{{"name":"wave","samplers":[{{"input":4,"output":{},"interpolation":"{}"}},
                                                     {{"input":6,"output":7,"interpolation":"STEP"}}],
              "channels":[{{"sampler":0,"target":{{"node":3,"path":"rotation"}}}},
                          {{"sampler":1,"target":{{"node":2,"path":"translation"}}}}]}}],
            "accessors":[
              {{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3","min":[0,1,0],"max":[0,3,0]}},
              {{"bufferView":1,"componentType":5121,"count":3,"type":"VEC4"}},
              {{"bufferView":2,"componentType":5126,"count":3,"type":"VEC4"}},
              {{"bufferView":3,"componentType":5126,"count":2,"type":"MAT4"}},
              {{"bufferView":4,"componentType":5126,"count":2,"type":"SCALAR","min":[0],"max":[1]}},
              {{"bufferView":5,"componentType":5126,"count":2,"type":"VEC4"}},
              {{"bufferView":6,"componentType":5126,"count":2,"type":"SCALAR","min":[0],"max":[0.5]}},
              {{"bufferView":7,"componentType":5126,"count":2,"type":"VEC3"}},
              {{"bufferView":3,"componentType":5126,"count":6,"type":"VEC4"}}],
            "bufferViews":[{{"buffer":0,"byteOffset":0,"byteLength":36}},{{"buffer":0,"byteOffset":36,"byteLength":12}},
              {{"buffer":0,"byteOffset":48,"byteLength":48}},{{"buffer":0,"byteOffset":96,"byteLength":128}},
              {{"buffer":0,"byteOffset":224,"byteLength":8}},{{"buffer":0,"byteOffset":232,"byteLength":32}},
              {{"buffer":0,"byteOffset":264,"byteLength":8}},{{"buffer":0,"byteOffset":272,"byteLength":24}}],
            "buffers":[{{"byteLength":296,"uri":"arm.bin"}}]}})",
            mesh_node, more, joints, joint_count == 2 ? R"(,"inverseBindMatrices":3)" : "",
            interpolation == "CUBICSPLINE" ? 8 : 5, interpolation); // a spline has three values for each time
        REQUIRE(write_text_atomic(dir / "arm.gltf", text));
        return cook::read_gltf(dir / "arm.gltf");
    }

    std::string error() const {
        const TempDir dir;
        const Result<cook::ImportedModel> model = read(dir);
        return model ? "no error" : model.error().to_string();
    }
};

struct Posed {
    std::vector<Mat4> places;
    std::vector<Mat4> skin;

    Posed(const Skeleton& skeleton, const Clip& clip, float seconds)
        : places(skeleton.joints.size())
        , skin(places.size()) {
        std::vector<JointPose> pose(places.size());
        sample(skeleton, clip, seconds, pose);
        to_model(skeleton, pose, places);
        to_skin(skeleton, places, skin);
    }
};

void check_near(const Vec3& found, const Vec3& expected, float tolerance = 1e-4f) {
    CAPTURE(found.x);
    CAPTURE(found.y);
    CAPTURE(found.z);
    CHECK(glm::distance(found, expected) < tolerance);
}

} // namespace

TEST_CASE("animation: the pose at a time is the file's") {
    const TempDir dir;
    const Result<cook::ImportedModel> model = Arm{}.read(dir);
    REQUIRE_MESSAGE(model, (model ? "" : model.error().to_string()));
    const Skeleton& skeleton = model->skeleton;
    REQUIRE(skeleton.joints.size() == 3); // with the armature, which holds the others up
    CHECK(skeleton.joints[0].name == "armature");
    CHECK(skeleton.joints[0].parent == kNoJoint);
    CHECK(skeleton.find("tip") == 2);
    CHECK(skeleton.joints[2].parent == skeleton.find("base"));
    CHECK(skeleton.find("nobody") == kNoJoint);
    REQUIRE(model->clips.size() == 1);
    const Clip& clip = model->clips[0];
    CHECK(clip.name == "wave");
    CHECK(clip.seconds == 1.f);

    const std::vector<VertexSkin>& skin = model->parts.at(0).mesh.skin;
    const std::vector<Vertex>& vertices = model->parts[0].mesh.vertices;
    REQUIRE(skin.size() == 3);
    CHECK(skin[0] == VertexSkin{.joints = {1, 0, 0, 0}, .weights = {255, 0, 0, 0}});
    CHECK(int{skin[1].weights[0]} + skin[1].weights[1] == 255);
    const auto vertex = [&](size_t i, float seconds) {
        return skinned(vertices[i].position, skin[i], Posed(skeleton, clip, seconds).skin);
    };
    // At rest, everything is where it was made.
    for (size_t i = 0; i < 3; ++i) {
        check_near(vertex(i, 0.f), vertices[i].position);
    }
    // Half of the way in half of the time, and the step has just been taken.
    check_near(Vec3(Posed(skeleton, clip, 0.5f).places[2][3]), {0.f, 2.f, -1.f});
    const float slanted = std::sin(kPi / 4.f);
    check_near(vertex(2, 0.5f), {-slanted, 2.f + slanted, -1.f});
    check_near(vertex(2, 0.49f), {-std::sin(0.49f * kPi / 2.f), 2.f + std::cos(0.49f * kPi / 2.f), 0.f});
    check_near(vertex(2, 1.f), {-1.f, 2.f, -1.f});
    check_near(vertex(1, 1.f), {0.f, 2.f, -1.f}); // it is where the tip turns
    check_near(vertex(0, 1.f), {0.f, 1.f, -1.f});
    // Nothing goes on after the end, or happens before the start.
    check_near(vertex(2, 7.f), vertex(2, 1.f));
    check_near(vertex(2, -1.f), vertex(2, 0.f));

    std::vector<JointPose> pose(3);
    std::vector<JointPose> end(3);
    sample(skeleton, clip, 0.f, pose);
    sample(skeleton, clip, 1.f, end);
    blend(pose, end, 0.5f);
    CHECK(pose[1].translation.z == doctest::Approx(-0.5f));
    CHECK(std::abs(glm::dot(pose[2].rotation, quat_from_axis_angle({0.f, 0.f, 1.f}, kPi / 4.f))) ==
          doctest::Approx(1.f));
}

TEST_CASE("animation: the cooked model moves as the file does, and its bounds hold every pose") {
    const TempDir dir;
    std::filesystem::create_directories(dir / "assets");
    REQUIRE(Arm{}.read(dir));
    std::filesystem::rename(dir / "arm.gltf", dir / "assets/arm.gltf");
    std::filesystem::rename(dir / "arm.bin", dir / "assets/arm.bin");
    const Result<cook::Report> report = cook::cook(dir / "assets", dir / "cooked");
    REQUIRE(report);
    REQUIRE(report->errors.empty());
    const Result<Model> model = load_model(dir / "cooked", "arm.gltf");
    REQUIRE_MESSAGE(model, (model ? "" : model.error().to_string()));
    REQUIRE(model->skeleton.joints.size() == 3);
    REQUIRE(model->clips.size() == 1);
    const Mesh& mesh = model->parts.at(0).mesh;
    REQUIRE(mesh.skin.size() == mesh.vertices.size());
    float furthest = 0.f;
    float highest = 0.f;
    for (const float seconds : {0.f, 0.25f, 0.5f, 0.75f, 1.f}) {
        const Posed posed(model->skeleton, model->clips[0], seconds);
        for (uint32_t i = 0; i < mesh.vertices.size(); ++i) {
            const Vec3 place = skinned(unpack(mesh, i).position, mesh.skin[i], posed.skin);
            furthest = std::max(furthest, glm::distance(place, mesh.bounds.center));
            highest = seconds == 0.f ? std::max(highest, place.y) : highest;
        }
    }
    CHECK(highest == doctest::Approx(3.f).epsilon(0.001)); // the skin went along with its vertex
    CHECK(furthest <= mesh.bounds.radius);
    CHECK(mesh.bounds.radius < 2.f * furthest);
}

TEST_CASE("animation: what cannot be used is refused with the reason") {
    CHECK(Arm{}.error() == "no error");
    const std::string many = Arm{.joint_count = 200}.error();
    CHECK(many.contains("201 joints"));
    CHECK(many.contains("up to 128"));
    CHECK(many.contains("arm.gltf"));
    const std::string curve = Arm{.interpolation = "CUBICSPLINE"}.error();
    CHECK(curve.contains("cubic splines"));
    CHECK(curve.contains("'wave'"));
    CHECK(curve.contains("'tip'"));
    CHECK(Arm{.mesh_node = R"({"name":"skin","mesh":0})"}.error().contains("mesh 'arm' has no skin"));
    CHECK(Arm{.second_time = 0.f}.error().contains("times do not grow"));
}
