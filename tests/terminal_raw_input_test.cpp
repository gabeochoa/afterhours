#include <afterhours/src/plugins/terminal/raw_input.h>
#include <deque>
#include <set>
#include <cstdio>
static int checks_run = 0, checks_passed = 0;
static void check_(bool c, const char *e, int l) {
  checks_run++;
  if (c) checks_passed++;
  else std::fprintf(stderr, "  FAIL: %s (line %d)\n", e, l);
}
#define CHECK(e) check_(static_cast<bool>(e), #e, __LINE__)

using namespace afterhours;
struct Injected {
  std::set<int> pressed;
  std::deque<int> chars;
  terminal::RawInputKeys keys() {
    return {[this](int k){ return pressed.count(k)>0; },
            [this]{ if(chars.empty()) return 0; int c=chars.front(); chars.pop_front(); return c; }};
  }
  void frame(terminal::RawInput &s, terminal::Console &c, std::set<int> p={}, std::deque<int> ch={}) {
    pressed=std::move(p); chars=std::move(ch);
    terminal::update_raw_input(s,c,keys());
  }
};
int main() {
  terminal::Console console;
  console.add_command({"greet","",[](terminal::Arguments){ return terminal::Result{"hi"}; },{"world"}});
  console.add_command({"good","",[](terminal::Arguments){ return terminal::Result{"g"}; }});
  terminal::RawInput state; Injected in;
  // Closed: typing is not consumed into input, return false lets game use WASD.
  in.pressed={}; in.chars={'w'};
  CHECK(!terminal::update_raw_input(state,console,in.keys()));
  CHECK(console.input.empty());
  // Grave opens and drains its own '`' so it never lands in the line.
  in.frame(state,console,{keys::GRAVE},{'`'});
  CHECK(state.open); CHECK(console.input.empty()); CHECK(in.chars.empty());
  in.frame(state,console,{},{'g','r'});
  CHECK(console.input=="gr");
  in.frame(state,console,{keys::TAB});
  CHECK(console.input=="greet ");
  in.frame(state,console,{},{'w'});
  in.frame(state,console,{keys::TAB});
  CHECK(console.input=="greet world ");
  in.frame(state,console,{keys::ENTER});
  CHECK(console.input.empty()); CHECK(console.history().size()==1);
  CHECK(console.output().back().text=="hi");
  // Draft survives history round trip.
  in.frame(state,console,{},{'x'});
  in.frame(state,console,{keys::UP}); CHECK(console.input=="greet world ");
  in.frame(state,console,{keys::UP}); CHECK(console.input=="greet world ");
  in.frame(state,console,{keys::DOWN}); CHECK(console.input=="x");
  in.frame(state,console,{keys::DOWN}); CHECK(console.input=="x");
  // UTF-8: control/surrogate rejected, backspace removes whole codepoint.
  console.input.clear();
  in.frame(state,console,{},{0xE9,1,127,0xD800,0x1F600});
  CHECK(console.input.size()==6);
  in.frame(state,console,{keys::BACKSPACE}); CHECK(console.input.size()==2);
  in.frame(state,console,{keys::BACKSPACE}); CHECK(console.input.empty());
  in.frame(state,console,{keys::BACKSPACE}); CHECK(console.input.empty());
  // Limit never splits a codepoint.
  state.max_input=3; in.frame(state,console,{},{'a',0xE9,'b'});
  CHECK(console.input.size()==3);
  // Escape closes, grave reopens with draft intact, custom toggle works.
  in.frame(state,console,{keys::ESCAPE}); CHECK(!state.open);
  in.frame(state,console,{keys::GRAVE}); CHECK(state.open && console.input.size()==3);
  state.toggle_key=keys::F1;
  in.frame(state,console,{keys::GRAVE},{'`'}); CHECK(state.open);
  // '`' is a literal now, subject to limit (already full)
  CHECK(console.input.size()==3);
  in.frame(state,console,{keys::F1}); CHECK(!state.open);
  // Missing callbacks are no-ops, not bad_function_call.
  CHECK(!terminal::update_raw_input(state,console,{}));
  state.open=true; CHECK(terminal::update_raw_input(state,console,{{[](int){return false;}},nullptr}));
  std::printf("%d/%d checks passed\n", checks_passed, checks_run);
  return checks_passed == checks_run && checks_run > 0 ? 0 : 1;
}
