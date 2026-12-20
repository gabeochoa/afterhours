#include <afterhours/src/plugins/vector_operators.h>
#include <cmath>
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
  // Before the using-declaration below there is deliberately no test: a
  // failure to compile can't be asserted at runtime. The header keeps the
  // operators in their own namespace and the types live elsewhere, so ADL
  // has nothing to find.
  using namespace afterhours::vector_operators;
  Vec2 a{1,2}, b{3,4};
  CHECK((a+b).x==4 && (a+b).y==6);
  CHECK((b-a).x==2 && (b-a).y==2);
  CHECK((-a).x==-1 && (-a).y==-2);
  CHECK((a*2.f).y==4 && (2.f*a).y==4);
  CHECK((b/2.f).x==1.5f);
  CHECK((a*b).x==3 && (a*b).y==8); // component-wise, as raymath multiply
  CHECK((b/b).x==1 && (b/b).y==1);
  Vec2 c=a; c+=b; CHECK(c.x==4); c-=b; CHECK(c.x==1); c*=3.f; CHECK(c.y==6); c/=3.f; CHECK(c.y==2);
  CHECK((a+b).x == vector2_add(a,b).x);
  Vec3 u{1,2,3}, v{4,5,6};
  CHECK((u+v).z==9 && (v-u).z==3 && (u*2.f).z==6 && (2.f*u).z==6);
  CHECK((u*v).z==18 && (-u).z==-3);
  Vec3 w=u; w+=v; CHECK(w.z==9);
  Vec4 p{1,2,3,4}, q{5,6,7,8};
  CHECK((p+q).w==12 && (q-p).w==4 && (p*0.5f).w==2 && (p*q).w==32);
  auto identity = matrix_identity();
  auto m = identity * identity;
  CHECK(m.m0==1 && m.m5==1 && m.m15==1 && m.m1==0);
  // Division by zero follows float rules rather than throwing, unlike the
  // vendored original
  CHECK(!std::isfinite((a/0.f).x));
  std::printf("%d/%d checks passed\n", checks_passed, checks_run);
  return checks_passed == checks_run && checks_run > 0 ? 0 : 1;
}
