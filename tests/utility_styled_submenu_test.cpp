#include <afterhours/src/plugins/ui/overlay.h>
#include <afterhours/src/plugins/ui/styled_text.h>
#include <cstdio>
static int checks_run = 0, checks_passed = 0;
static void check_(bool c, const char *e, int l) {
  checks_run++;
  if (c) checks_passed++;
  else std::fprintf(stderr, "  FAIL: %s (line %d)\n", e, l);
}
#define CHECK(e) check_(static_cast<bool>(e), #e, __LINE__)

using namespace afterhours;
int main() {
  const Color white{255,255,255,255}, gold{255,203,0,255}, red{255,0,0,255};
  auto resolve = [&](std::string_view n) -> std::optional<Color> {
    if (n=="Gold") return gold; if (n=="Error") return red; return std::nullopt; };
  auto runs = ui::parse_styled_text("[COLOR:Gold]+5[/COLOR] gold, [BOLD]now[/BOLD]!", white, resolve);
  CHECK(runs.size()==4);
  CHECK(runs[0].text=="+5" && runs[0].color.r==255 && runs[0].color.g==203);
  CHECK(runs[1].text==" gold, " && runs[1].color.g==255); // [/COLOR] really ends it
  CHECK(runs[2].text=="now" && runs[2].weight==colors::FontWeight::Bold);
  CHECK(runs[3].weight==colors::FontWeight::Regular);
  // Nesting: inner color pops back to outer, bold counts
  runs = ui::parse_styled_text("[COLOR:Gold]a[COLOR:Error]b[/COLOR]c[/COLOR]d", white, resolve);
  CHECK(runs.size()==4 && runs[2].color.g==203 && runs[3].color.g==255);
  runs = ui::parse_styled_text("[BOLD][BOLD]a[/BOLD]b[/BOLD]c", white, resolve);
  CHECK(runs[1].weight==colors::FontWeight::Bold && runs[2].weight==colors::FontWeight::Regular);
  // Unbalanced closers don't underflow; unclosed openers run to the end
  CHECK(ui::strip_styled_markup("[/BOLD][/COLOR]x")=="x");
  runs = ui::parse_styled_text("[BOLD]rest", white, resolve);
  CHECK(runs.size()==1 && runs[0].weight==colors::FontWeight::Bold);
  CHECK(ui::strip_styled_markup("[BOLD]a[RESET]b")=="ab");
  runs = ui::parse_styled_text("[COLOR:Gold][BOLD]a[RESET]b", white, resolve);
  CHECK(runs[1].color.g==255 && runs[1].weight==colors::FontWeight::Regular);
  // Unknown brackets and unclosed [ stay visible; [[ escapes; unknown color keeps current
  CHECK(ui::strip_styled_markup("press [E] now")=="press [E] now");
  CHECK(ui::strip_styled_markup("a [BOLD")=="a [BOLD");
  CHECK(ui::strip_styled_markup("[[BOLD]")=="[BOLD]");
  CHECK(ui::strip_styled_markup("[COLOR:]x")=="[COLOR:]x");
  runs = ui::parse_styled_text("[COLOR:Nope]x[/COLOR]", white, resolve);
  CHECK(runs[0].color.g==255);
  CHECK(ui::strip_styled_markup("[ITALIC]x[/ITALIC]")=="x");
  CHECK(ui::parse_styled_text("", white, resolve).empty());
  CHECK(ui::parse_styled_text("[BOLD][/BOLD]", white, resolve).empty());
  CHECK(ui::strip_styled_markup("[COLOR:Gold]5 gold[/COLOR]")=="5 gold");

  namespace ov = ui::overlay;
  auto p = ov::place_submenu({100,50,180,300}, 80, 176, 200, 800, 600);
  CHECK(p.x==276 && p.y==80 && !p.flipped && p.used==ov::Placement::Right); // 4px overlap
  p = ov::place_submenu({600,50,180,300}, 80, 176, 200, 800, 600);
  CHECK(p.flipped && p.used==ov::Placement::Left && p.x==428);
  p = ov::place_submenu({100,50,180,300}, 560, 176, 200, 800, 600);
  CHECK(p.y==396); // clamped with inset, not to 400
  p = ov::place_submenu({100,50,180,300}, -20, 176, 200, 800, 600);
  CHECK(p.y==4);
  // Neither side fits: stays right and clamps, unlike place()
  p = ov::place_submenu({300,50,200,300}, 80, 400, 200, 800, 600);
  CHECK(!p.flipped && p.x==396);
  // Bigger than the screen still lands at the inset
  p = ov::place_submenu({100,50,180,300}, 80, 900, 700, 800, 600);
  CHECK(p.x==4 && p.y==4);
  // Exact fit on the right does not flip
  p = ov::place_submenu({416,50,180,300}, 80, 200, 200, 800, 600, 4, 4);
  CHECK(!p.flipped);
  // A level below a flip inherits the direction. Judged alone this panel
  // has room on its right, but that's where the menu it came from already is.
  p = ov::place_submenu({344,50,220,300}, 80, 220, 200, 800, 600, 4, 4,
                        ov::Placement::Left);
  CHECK(!p.flipped && p.used==ov::Placement::Left && p.x==128);
  // Left can't fit and right can, so it flips back rather than clamping over
  // its parent.
  p = ov::place_submenu({100,50,180,300}, 80, 176, 200, 800, 600, 4, 4,
                        ov::Placement::Left);
  CHECK(p.flipped && p.used==ov::Placement::Right && p.x==276);
  // Neither side fits: it stays on the side it preferred.
  p = ov::place_submenu({300,50,200,300}, 80, 400, 200, 800, 600, 4, 4,
                        ov::Placement::Left);
  CHECK(!p.flipped && p.used==ov::Placement::Left && p.x==4);
  std::printf("%d/%d checks passed\n", checks_passed, checks_run);
  return checks_passed == checks_run && checks_run > 0 ? 0 : 1;
}
