// Motion's one matrix meeting paint's clips: the combinations neither
// cluster could stage alone.
#include "ui_test_harness.h"
#include <afterhours/src/graphics.h>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

namespace {
const Color BACKDROP{24, 30, 58, 255};
const Color TEAL{20, 150, 140, 255};
const Color BRASS{212, 160, 55, 255};
ComponentConfig at(float x, float y, float w, float h) {
  return ComponentConfig{}.with_size({pixels(w), pixels(h)})
      .with_absolute_position(x, y).with_skip_grid_snap(true);
}
std::optional<RGBACapture> render(ImmTestHarness &h, bool batched) {
  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  h.layout_only();
  graphics::begin_frame();
  graphics::clear_background(BACKDROP);
  if (batched)
    RenderBatched<ui_test::TestInputAction>{}.for_each_with_derived(h.root(), h.context(), fonts, 0.f);
  else
    RenderImm<ui_test::TestInputAction>{}.for_each_with_derived(h.root(), h.context(), fonts, 0.f);
  graphics::end_frame();
  return capture_render_texture_rgba(graphics::get_render_texture());
}
Color pixel(const RGBACapture &c, Vector2Type p) {
  int x = std::clamp((int)std::lround(p.x),0,c.width-1), y=std::clamp((int)std::lround(p.y),0,c.height-1);
  size_t i=((size_t)y*c.width+x)*4; return Color{c.pixels[i],c.pixels[i+1],c.pixels[i+2],c.pixels[i+3]};
}
bool near(Color a, Color b,int tol=20){return std::abs(a.r-b.r)<=tol&&std::abs(a.g-b.g)<=tol&&std::abs(a.b-b.b)<=tol;}

void rounded(bool batched) {
  ImmTestHarness h; h.begin_frame();
  auto card=div(h.context(),mk(h.root(),0),at(180,120,240,170)
    .with_custom_background(Color{30,34,52,255}).with_rounded_corners(std::bitset<4>().set())
    .with_corner_radii(CornerRadii{60,0,60,0}).with_overflow(Overflow::Hidden)
    .with_scale(1.25f).with_skew_x(18.f));
  auto content=div(h.context(),mk(card.ent(),0),at(0,0,240,170).with_custom_background(TEAL).disable_rounded_corners());
  h.layout_only();
  auto m=*ui::detail::resolve_matrix_transform(card.ent());
  auto cap=render(h,batched); CHECK(cap.has_value()); if(!cap)return;
  CHECK(near(pixel(*cap,m.map({186,126})),BACKDROP));
  CHECK(near(pixel(*cap,m.map({414,126})),TEAL));
  CHECK(near(pixel(*cap,m.map({414,284})),BACKDROP));
  CHECK(near(pixel(*cap,m.map({186,284})),TEAL));
  auto cut=m.map({186,126}); auto kept=m.map({414,126});
  CHECK(!ui::detail::point_in_hit_rect(content.ent(),content.ent().get<UIComponent>(),{cut.x,cut.y}));
  CHECK(ui::detail::point_in_hit_rect(content.ent(),content.ent().get<UIComponent>(),{kept.x,kept.y}));
}
void polygon_glass(bool batched) {
  ImmTestHarness h; h.begin_frame();
  auto panel=div(h.context(),mk(h.root(),0),at(90,90,260,190)
    .with_custom_background(TEAL).disable_rounded_corners()
    .with_clip_path({{0,0},{1,0},{0,1}}).with_perspective(8.f,-28.f,700.f)
    .with_clip_inset(0.f,0.f,0.f,35.f));
  auto child=div(h.context(),mk(panel.ent(),0),at(0,0,260,190).with_custom_background(BRASS).disable_rounded_corners());
  auto glass=div(h.context(),mk(h.root(),1),at(460,100,220,170)
    .with_transparent_bg().with_rounded_corners(std::bitset<4>().set())
    .with_corner_radii(CornerRadii{0,55,0,55}).with_backdrop_blur(12.f,Color{220,80,60,200})
    .with_scale(1.15f).with_skew_x(-14.f));
  h.layout_only();
  auto m=*ui::detail::resolve_matrix_transform(panel.ent());
  auto g=*ui::detail::resolve_matrix_transform(glass.ent());
  auto cap=render(h,batched); CHECK(cap.has_value()); if(!cap)return;
  CHECK(near(pixel(*cap,m.map({170,145})),BRASS,28));
#ifdef AFTER_HOURS_USE_RAYLIB
  CHECK(near(pixel(*cap,m.map({300,250})),BACKDROP,28)); // polygon
#endif
  CHECK(near(pixel(*cap,g.map({466,106})),BACKDROP,30)==false);
  CHECK(near(pixel(*cap,g.map({674,106})),BACKDROP));
  CHECK(near(pixel(*cap,g.map({466,264})),BACKDROP));
  auto kept=m.map({170,145}); auto cut=m.map({300,250});
  CHECK(ui::detail::point_in_hit_rect(child.ent(),child.ent().get<UIComponent>(),{kept.x,kept.y}));
  CHECK(!ui::detail::point_in_hit_rect(child.ent(),child.ent().get<UIComponent>(),{cut.x,cut.y}));
}
} // namespace
TEST(skewed_scaled_rounded_clip_imm){rounded(false);}
TEST(skewed_scaled_rounded_clip_batched){rounded(true);}
TEST(perspective_polygon_and_skewed_glass_imm){polygon_glass(false);}
TEST(perspective_polygon_and_skewed_glass_batched){polygon_glass(true);}

TEST(the_two_perspective_spellings_are_one_matrix) {
  ImmTestHarness h; h.begin_frame();
  auto a=div(h.context(),mk(h.root(),0),at(80,100,220,180).with_custom_background(TEAL).with_origin(0.f,.5f).with_perspective(6.f,-34.f,760.f));
  auto b=div(h.context(),mk(h.root(),1),at(430,100,220,180).with_custom_background(TEAL).with_origin(0.f,.5f).with_rotate_x(6.f).with_rotate_y(-34.f).with_perspective(760.f));
  h.layout_only();
  auto ma=*ui::detail::resolve_matrix_transform(a.ent()); auto mb=*ui::detail::resolve_matrix_transform(b.ent());
  for(Vector2Type p : {Vector2Type{0,0},Vector2Type{220,0},Vector2Type{220,180},Vector2Type{70,90}}) {
    auto x=ma.map({80+p.x,100+p.y}); auto y=mb.map({430+p.x,100+p.y});
    CHECK_APPROX(y.x-x.x,350.f); CHECK_APPROX(y.y,x.y);
  }
  auto cap=render(h,true); CHECK(cap.has_value()); if(!cap)return;
  int differing=0;
  for(int y=60;y<330;y++) for(int x=60;x<330;x++)
    if(!near(pixel(*cap,{(float)x,(float)y}),pixel(*cap,{(float)x+350,(float)y}),8)) differing++;
  CHECK(differing < 40);
}

TEST(flip_and_world_panel_keep_their_clips) {
  ImmTestHarness h; FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT,get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT,get_default_font());
  h.begin_frame();
  auto card=div(h.context(),mk(h.root(),0),at(100,80,220,150)
    .with_custom_background(Color{30,34,52,255}).with_rounded_corners(std::bitset<4>().set())
    .with_corner_radius(45).with_overflow(Overflow::Hidden).with_scale(1.1f));
  auto content=div(h.context(),mk(card.ent(),0),at(0,0,220,150).with_custom_background(TEAL).disable_rounded_corners());
  // What layout animation writes mid-flight: outside the widget transform.
  card.ent().get<HasUIModifiers>().layout_transform=Transform2D::translation(70.f,35.f);
  const WorldCamera camera{{560.f,360.f},{500.f,300.f},1.5f};
  auto panel=div(h.context(),mk(h.root(),1),at(420,240,180,130)
    .with_world_anchor(camera,5.f).with_custom_background(Color{30,34,52,255})
    .with_rounded_corners(std::bitset<4>().set()).with_corner_radii(CornerRadii{45,0,45,0})
    .with_overflow(Overflow::Hidden).with_scale(1.2f).with_skew_x(10.f));
  auto world_child=div(h.context(),mk(panel.ent(),0),at(0,0,180,130).with_custom_background(BRASS).disable_rounded_corners());
  h.layout_only();
  auto m=*ui::detail::resolve_matrix_transform(card.ent());
  auto w=*ui::detail::resolve_matrix_transform(panel.ent());
  graphics::begin_frame(); graphics::clear_background(BACKDROP);
  WorldQueue<ui_test::TestInputAction> q(camera); q.panel(panel.ent().id); q.flush(h.context(),fonts);
  RenderImm<ui_test::TestInputAction>{}.for_each_with_derived(h.root(),h.context(),fonts,0.f);
  graphics::end_frame();
  auto cap=capture_render_texture_rgba(graphics::get_render_texture());
  CHECK(cap.has_value()); if(!cap)return;
  CHECK(near(pixel(*cap,m.map({105,85})),BACKDROP));
  CHECK(near(pixel(*cap,m.map({210,155})),TEAL));
  auto at_world=[&](Vector2Type p){return camera.world_to_screen(w.map(p));};
  CHECK(near(pixel(*cap,at_world({425,245})),BACKDROP,28));
  CHECK(near(pixel(*cap,at_world({595,245})),BRASS,28));
  auto kept=at_world({595,245}); auto cut=at_world({425,245});
  CHECK(ui::detail::point_in_hit_rect(world_child.ent(),world_child.ent().get<UIComponent>(),{kept.x,kept.y}));
  CHECK(!ui::detail::point_in_hit_rect(world_child.ent(),world_child.ent().get<UIComponent>(),{cut.x,cut.y}));
  (void)content;
}
TEST(clip_insets_clip_content_glass_and_scrollbars) {
  for (bool batched : {false, true}) {
    ImmTestHarness h; h.begin_frame();
    auto panel=div(h.context(),mk(h.root(),0),at(70,70,220,150)
      .with_custom_background(TEAL).disable_rounded_corners()
      .with_skew_x(18.f).with_clip_inset(0.f,0.f,0.f,80.f));
    auto glass=div(h.context(),mk(h.root(),1),at(430,80,240,170)
      .with_transparent_bg().with_rounded_corners(std::bitset<4>().set())
      .with_corner_radius(24)
      .with_backdrop_blur(12.f,Color{220,60,45,220})
      .with_skew_x(-12.f)
      .with_clip_inset(ClipInset{.left=80.f,.feather=60.f}));
    auto clip=div(h.context(),mk(h.root(),2),at(100,330,240,180)
      .with_transparent_bg().disable_rounded_corners()
      .with_overflow(Overflow::Hidden).with_skew_x(30.f));
    auto view=div(h.context(),mk(clip.ent(),0),at(120,0,180,180)
      .with_custom_background(Color{40,50,60,255})
      .with_overflow(Overflow::Scroll,Axis::Y));
    div(h.context(),mk(view.ent(),0),at(0,0,180,420)
      .with_custom_background(Color{40,50,60,255}));
    auto &scroll=view.ent().get<HasScrollView>();
    scroll.scrollbar_track_color=Color{240,30,40,255};
    scroll.scrollbar_thumb_color=Color{240,30,40,255};
    h.layout_only();
    auto m=*ui::detail::resolve_matrix_transform(panel.ent());
    auto g=*ui::detail::resolve_matrix_transform(glass.ent());
    auto v=*ui::detail::resolve_matrix_transform(view.ent());
    auto cap=render(h,batched); CHECK(cap.has_value()); if(!cap) continue;
    CHECK(near(pixel(*cap,m.map({100,145})),BACKDROP));
    CHECK(near(pixel(*cap,m.map({220,145})),TEAL));
    CHECK(near(pixel(*cap,g.map({460,165})),BACKDROP,28));
    const Color centre=pixel(*cap,g.map({620,165}));
    CHECK(centre.r > 130 && centre.r > centre.b + 50);
#ifdef AFTER_HOURS_USE_RAYLIB
    const Color feather=pixel(*cap,g.map({515,165}));
    CHECK(feather.r < centre.r - 35);
#endif
    // The bar is inside the skewed clip's bounding box here, but outside
    // the clip itself.
    CHECK(near(pixel(*cap,v.map({397,350})),BACKDROP,28));
  }
}

TEST(travelling_focus_leaves_the_clip_and_scaled_halo_is_solid) {
  for (bool batched : {false, true}) {
    ImmTestHarness h; h.begin_frame();
    h.context().theme.focus=Color{240,40,35,255};
    h.context().theme.focus_ring_contrast=false;
    h.context().theme.focus_ring_thickness=3.f;
    auto clip=div(h.context(),mk(h.root(),0),at(80,80,170,130)
      .with_transparent_bg().with_overflow(Overflow::Hidden));
    auto btn=button(h.context(),mk(clip.ent(),0),at(20,30,100,50)
      .with_custom_background(TEAL));
    h.layout_only();
    h.context().visual_focus_id=btn.ent().id;
    btn.ent().addComponent<HasTravelingFocusRing>().rect={420,300,110,55};
    auto cap=render(h,batched); CHECK(cap.has_value()); if(!cap) continue;
    CHECK(pixel(*cap,{475,299}).r > 180);
  }
  for (bool batched : {false, true}) {
    ImmTestHarness h; h.begin_frame();
    h.context().theme.focus=Color{240,40,35,255};
    h.context().theme.focus_ring_contrast=false;
    h.context().theme.focus_ring_thickness=2.f;
    auto btn=button(h.context(),mk(h.root(),0),at(300,220,90,50)
      .with_custom_background(TEAL).with_scale(3.f)
      .with_focus_ring_offset(0.f)
      .with_focus_ring_style(FocusRingStyle{.halo_spread=10.f,
                                            .halo_color=Color{240,40,35,255}}));
    h.layout_only();
    h.context().visual_focus_id=btn.ent().id;
    auto m=*ui::detail::resolve_matrix_transform(btn.ent());
    auto cap=render(h,batched); CHECK(cap.has_value()); if(!cap) continue;
    for (float y : {213.f,216.f,219.f})
      CHECK(pixel(*cap,m.map({345,y})).r > 180);
  }
}

TEST(world_polygon_outside_the_logical_screen) {
  ImmTestHarness h; FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT,get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT,get_default_font());
  h.begin_frame();
  const WorldCamera camera{{400.f,300.f},{1200.f,900.f},1.5f};
  std::optional<RenderPrimitive::DrawContext> seen;
  auto panel=div(h.context(),mk(h.root(),0),at(1120,820,180,130)
    .with_world_anchor(camera,5.f).with_custom_background(TEAL)
    .disable_rounded_corners().with_clip_path({{0,0},{1,0},{0,1}})
    .with_scale(1.2f)
    .with_on_draw_fg([&](RenderPrimitive::DrawContext d){seen=d;}));
  div(h.context(),mk(panel.ent(),0),at(0,0,180,130)
    .with_custom_background(BRASS).disable_rounded_corners());
  h.layout_only();
  auto m=*ui::detail::resolve_matrix_transform(panel.ent());
  graphics::begin_frame(); graphics::clear_background(BACKDROP);
  WorldQueue<ui_test::TestInputAction> q(camera);
  q.panel(panel.ent().id); q.flush(h.context(),fonts);
  graphics::end_frame();
  auto cap=capture_render_texture_rgba(graphics::get_render_texture());
  CHECK(cap.has_value()); if(!cap) return;
  auto at_world=[&](Vector2Type p){return camera.world_to_screen(m.map(p));};
  CHECK(near(pixel(*cap,at_world({1150,850})),BRASS,28));
#ifdef AFTER_HOURS_USE_RAYLIB
  CHECK(near(pixel(*cap,at_world({1270,925})),BACKDROP,28));
#endif
  CHECK(seen.has_value());
  if (seen) {
    const RectangleType want=ui::detail::on_screen_bounds(
        panel.ent(),panel.ent().get<UIComponent>().rect());
    CHECK_APPROX(seen->screen_rect().x,want.x);
    CHECK_APPROX(seen->screen_rect().y,want.y);
    CHECK_APPROX(seen->screen_rect().width,want.width);
  }
}

int main(){
 graphics::Config c; c.display=graphics::DisplayMode::Headless; c.width=800;c.height=600;
 if(!graphics::init(c))return 1;
 int r=ui_test::run_registered_tests("transform clips"); graphics::shutdown(); return r;
}
