#include <afterhours/src/glsl_es.h>

#include <cstdio>
#include <string>

using namespace afterhours::glsl;
static int run_count = 0, passed = 0;
static void check(bool c, const std::string &what) {
  ++run_count;
  if (c) ++passed;
  else std::fprintf(stderr, "  FAIL: %s\n", what.c_str());
}
static bool has(const std::string &s, const char *needle) {
  return s.find(needle) != std::string::npos;
}

int main() {
  const char *fs = R"(#version 330
// noperspective in a comment stays, and so does double
in vec2 fragTexCoord;
noperspective in float edge;
uniform sampler2D texture0;
out vec4 finalColor;
void main() { finalColor = texture(texture0, fragTexCoord) * edge; }
)";
  const auto out = to_es300(fs, Stage::Fragment);
  check(out.changed && out.source.starts_with("#version 300 es\n"),
        "version first, ES spelling");
  check(has(out.source, "precision highp float;"), "fragment precision added");
  check(has(out.source, "precision highp sampler2D;"), "sampler precision too");
  check(has(out.source, "\n in float edge;"), "qualifier dropped");
  check(has(out.source, "// noperspective in a comment stays"),
        "comments byte for byte");
  check(out.problems.empty(), "a comment saying double is not a problem");
  check(has(out.source, "out vec4 finalColor;"), "the shader is still itself");

  const auto vs = to_es300("\n#version 410 core\nlayout(location = 0) in vec3 p;\n"
                           "void main() { gl_Position = vec4(p, 1.0); }\n",
                           Stage::Vertex);
  check(vs.changed && has(vs.source, "layout(location = 0)"),
        "410 core, locations kept, leading blank line forgiven");
  check(!has(vs.source, "sampler2D;"), "no sampler precision in a vertex shader");

  const std::string es = "#version 300 es\nprecision highp float;\nvoid main() {}\n";
  check(!to_es300(es, Stage::Fragment).changed, "ES is not ours to touch");
  check(!to_es300("void main() {}\n", Stage::Fragment).changed,
        "no version, no guess");
  const auto old = to_es300("#version 460\nvoid main() {}\n", Stage::Fragment);
  check(!old.changed && old.problems.size() == 1,
        "outside the subset says so and changes nothing");

  const auto hard = to_es300(
      "#version 330\n#extension GL_ARB_gpu_shader_fp64 : enable\n"
      "uniform double scale;\nuniform double other;\nvoid main() {}\n",
      Stage::Fragment);
  check(hard.changed && !has(hard.source, "#extension"), "extension line dropped");
  check(has(hard.source, "uniform double scale;"),
        "unsupported code left where the compiler can point at it");
  check(hard.problems.size() == 2, "dropped extension and double, each once");

  const auto own = to_es300("#version 330\nprecision mediump float;\nvoid main() {}\n",
                            Stage::Fragment);
  check(!has(own.source, "precision highp float;"),
        "a shader that chose its precision keeps it");
  const auto legacy = to_es300("#version 330\nuniform sampler2D t;\n"
                               "void main() { gl_FragDepth = texture2D(t, vec2(0.0)).r; }\n",
                               Stage::Fragment);
  check(has(legacy.source, "texture(t,") && !has(legacy.source, "texture2D("),
        "texture2D becomes texture");
  const auto commented = to_es300("/* license */\n#version 330\nvoid main() {}\n",
                                  Stage::Vertex);
  check(commented.changed && commented.source.starts_with("#version 300 es"),
        "a comment before the version does not defeat it");

  std::printf("glsl_es_test: %d/%d\n", passed, run_count);
  return passed == run_count ? 0 : 1;
}
