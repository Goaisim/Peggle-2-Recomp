// SPDX-License-Identifier: GPL-3.0-or-later
// Adapted from ChanseyIsTheBest/peggle2-nx (GPL-3.0) for Peggle-2-Recomp.
#include "magical_masters.h"

#include "generated/default/peggle2_init.h"

#include <algorithm>
#include <atomic>
#include <bit>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/image_info.h>
#include <rex/logging.h>
#include <rex/runtime.h>
#include <rex/system/function_dispatcher.h>

REXCVAR_DEFINE_BOOL(peggle2_dlc_powers, true, "MagicalMasters",
                    "Enable PS4 Magical Masters powers (Windy PurplePegs & Jimmy Extended MultiBall)")
    .lifecycle(rex::cvar::Lifecycle::kRequiresRestart);
REXCVAR_DEFINE_BOOL(peggle2_dlc_master_select, true, "MagicalMasters",
                    "Enable 2-row Master Select & 6-costume state support when PS4 content is present")
    .lifecycle(rex::cvar::Lifecycle::kRequiresRestart);
REXCVAR_DEFINE_BOOL(peggle2_dlc_mp_masters, true, "MagicalMasters",
                    "Enable 7-master Multiplayer Lobby layout when PS4 multiplayer art is present")
    .lifecycle(rex::cvar::Lifecycle::kRequiresRestart);
REXCVAR_DEFINE_BOOL(peggle2_dlc_overlays, true, "MagicalMasters",
                    "Render Windy ultraviolet screen & Jimmy spotlights as triangle meshes");
REXCVAR_DEFINE_BOOL(peggle2_dlc_motion, true, "MagicalMasters",
                    "Enable PS4 Bezier fairy paths, CurvedVal timing, and bounced Jimmy look-ahead");
REXCVAR_DEFINE_BOOL(peggle2_dlc_log, false, "MagicalMasters",
                    "Log Magical Masters power, Wwise voice, and resource diagnostics");

// Base Xbox 360 guest symbols called directly (__imp__) by weak-symbol hooks.
extern "C" {
REX_FUNC(__imp__sub_82874588);  // Static initializers / MultiBall registration
REX_FUNC(__imp__sub_821B23D8);  // MultiBall::GetRtClass
REX_FUNC(__imp__sub_821B4148);  // MultiBall::Factory
REX_FUNC(__imp__sub_821B24B0);  // MultiBall::DeclareSymbols
REX_FUNC(__imp__sub_821F8AB0);  // SingleplayerMasterSelectScene::PlaceButtons
REX_FUNC(__imp__sub_82261E60);  // Refresh selected master, including Random
REX_FUNC(__imp__sub_82261DB8);  // Select button and update its PopAnim, costume and model
REX_FUNC(__imp__sub_821F8390);  // MasterSelect costume PopAnim state setup
REX_FUNC(__imp__sub_821F95A0);  // MasterSelect costume picture hide
REX_FUNC(__imp__sub_821F9618);  // MasterSelect costume picture show
REX_FUNC(__imp__sub_82206AC0);  // MultiplayerLobbyLayout::InitButtons
REX_FUNC(__imp__sub_82207C30);  // MultiplayerLobbyLayout::PostButtonInit
REX_FUNC(__imp__sub_82207658);  // MultiplayerLobbyLayout::PlaceButtons
REX_FUNC(__imp__sub_822346A8);  // Layout widget placer helper
REX_FUNC(__imp__sub_8245E890);  // Async guest texture LockRect row copy
REX_FUNC(__imp__sub_8252FC18);  // Wwise source factory
REX_FUNC(__imp__sub_8256FEB8);  // Wwise PCM bank source start
REX_FUNC(__imp__sub_8236EF40);  // Engine formatted log helper (narrow)
REX_FUNC(__imp__sub_8236EFB8);  // Engine formatted log helper (wide)

// Engine/PopCap framework helpers in Xbox 360 guest code
REX_FUNC(__imp__sub_82369B48);  // operator new(size)
REX_FUNC(__imp__sub_825EE8C0);  // operator delete(ptr)
REX_FUNC(__imp__sub_8237FEC0);  // RtClass::RtClass(this)
REX_FUNC(__imp__sub_821B22E8);  // MasterPower::GetRtClass()
REX_FUNC(__imp__sub_82419708);  // Reflection system singleton
REX_FUNC(__imp__sub_8241C5F8);  // TypeBuilder(system)
REX_FUNC(__imp__sub_8236D6A0);  // std::string::string(this, chars)
REX_FUNC(__imp__sub_82382BB8);  // std::string::~string(this)
REX_FUNC(__imp__sub_8236DF20);  // std::string copy ctor(this, other)
REX_FUNC(__imp__sub_822B78F8);  // MasterPower::MasterPower(this)
REX_FUNC(__imp__sub_822B7AB8);  // MasterPower::~MasterPower(this)
REX_FUNC(__imp__sub_822B7B68);  // MasterPower::OnGreenPegHit(this, target, ball)
REX_FUNC(__imp__sub_822B7D28);  // MasterPower::OnBallFired(this, ball)
REX_FUNC(__imp__sub_822B8458);  // MasterPower::OnSwitchedOff(this)
REX_FUNC(__imp__sub_821B3488);  // MultiBall::MultiBall(this)
REX_FUNC(__imp__sub_821B3538);  // MultiBall deleting dtor(this, flags)
REX_FUNC(__imp__sub_82152068);  // Ball::Create()
REX_FUNC(__imp__sub_8223B138);  // Simulation::Add(sim, obj, 0)
REX_FUNC(__imp__sub_821A5E40);  // vector<T*>::push_back(vec, T**)
REX_FUNC(__imp__sub_8219B390);  // Ball::PostPlace(ball)
REX_FUNC(__imp__sub_821513E0);  // vector<T*> copy(out, src)
REX_FUNC(__imp__sub_8223AEA8);  // Simulation::Shuffle(sim, vec)
REX_FUNC(__imp__sub_82439218);  // RNG::NextInt(rng, n)
REX_FUNC(__imp__sub_8238A088);  // ResourceManager::Lookup
REX_FUNC(__imp__sub_8214FC30);  // ResourceRef::Assign
REX_FUNC(__imp__sub_8214F1B0);  // ResourceType Image
REX_FUNC(__imp__sub_82168D48);  // ResourceType PopAnim
REX_FUNC(__imp__sub_8238CDF8);  // ResourceType PIEffect
REX_FUNC(__imp__sub_8215A1C0);  // ResourceRef -> PopAnim
REX_FUNC(__imp__sub_82153120);  // ResourceRef -> PIEffect
REX_FUNC(__imp__sub_82399DC0);  // ImageManager singleton
REX_FUNC(__imp__sub_8214F248);  // ResourceRef -> Image(mgr, ref)
REX_FUNC(__imp__sub_82153480);  // Image::IsValid(image)
REX_FUNC(__imp__sub_8218CF10);  // GameAnim::GameAnim(this, owner, popanim)
REX_FUNC(__imp__sub_8218D7C8);  // GameAnim::PlayLabel
REX_FUNC(__imp__sub_8218D2A8);  // GameAnim::Draw(this, graphics)
REX_FUNC(__imp__sub_823B54F0);  // PIEffect clone
REX_FUNC(__imp__sub_823BADE8);  // PIEffect::Update
REX_FUNC(__imp__sub_823A6708);  // PIEffect::Draw(this, graphics)
REX_FUNC(__imp__sub_823BE5A8);  // Graphics::SetColor
REX_FUNC(__imp__sub_823BF748);  // Graphics::FillRect
REX_FUNC(__imp__sub_823BDD98);  // Graphics::DrawTriangles
REX_FUNC(__imp__sub_821D4E18);  // StyleShotAward::Init
REX_FUNC(__imp__sub_821D4F30);  // GameRules::QueueStyleShot
REX_FUNC(__imp__sub_823E6680);  // CurvedVal::CurvedVal
REX_FUNC(__imp__sub_823E5EC8);  // CurvedVal::GetOutVal
REX_FUNC(__imp__sub_821F8D78);  // MasterSelect costume PopAnim getter
REX_FUNC(__imp__sub_821F9498);  // MasterSelect costume locked query
REX_FUNC(__imp__sub_821F96B0);  // MasterSelectLayout ref deref
REX_FUNC(__imp__sub_82163B08);  // Layout ref valid check
REX_FUNC(__imp__sub_8222AA38);  // StateMachine::SetStateFlag
REX_FUNC(__imp__sub_8222AD10);  // StateMachine::CommitState
REX_FUNC(__imp__sub_8222B5D8);  // StateMap::operator[]
REX_FUNC(__imp__sub_8222B2C8);  // AnimPlayer::BindStateMachine
REX_FUNC(__imp__sub_8222A818);  // StateMachine::AddTransition
REX_FUNC(__imp__sub_82191080);  // StateEntry::Init
REX_FUNC(__imp__sub_8225D5D0);  // Container::FindChild(container, name_ptr)
REX_FUNC(__imp__sub_82209048);  // Lobby button map::operator[](id)
REX_FUNC(__imp__sub_82203FD8);  // MultiplayerMasterButton ctor(btn, group_str)
}

namespace peggle2::mm {
namespace {

std::atomic<bool> g_mod_configured{false};
std::atomic<bool> g_ps4_content_detected{false};
std::atomic<int> g_master_slot{-1};
std::atomic<int> g_requested_slot{-1};
std::atomic<uint32_t> g_master_slots{0};
std::atomic<int> g_six_costumes_detected{-1};  // -1 unknown, 0 no, 1 yes
std::atomic<uint32_t> g_windy_vtable_ea{0};
std::atomic<uint64_t> g_texture_writes{0};

constexpr uint32_t kApp = 0x82D8D748u;
constexpr uint32_t kMastersBegin = (0x416C8000u << 1) + 0x1F1Cu;  // 0x82D91F1C
constexpr uint32_t kMastersEnd = kMastersBegin + 4;
constexpr uint32_t kLobbyMasters = 5;
constexpr uint32_t kMostMasters = 7;

constexpr uint32_t kFairyTrailEffect = 0x82D8EF58u;
constexpr uint32_t kPurpleSparklesEffect = 0x82D8F140u;
constexpr uint32_t kBallImage = 0x82D8EDB8u;

constexpr float kTick = 1.0f / 60.0f;

namespace power {
constexpr uint32_t kRenderer = 8;
constexpr uint32_t kState = 16;
constexpr uint32_t kBoard = 24;
constexpr uint32_t kRules = 28;
constexpr uint32_t kBall = 32;
constexpr uint32_t kTurns = 44;
constexpr uint32_t kRepeat = 49;
constexpr uint32_t kSlots = 53;
constexpr uint32_t kRendererSlots = 22;
constexpr uint32_t kVtable = 0x820E374Cu;
constexpr uint32_t kRendererVtable = 0x820D4994u;
}  // namespace power

namespace target {
constexpr uint32_t kState = 140;
constexpr uint32_t kType = 144;
constexpr uint32_t kFlags = 148;
}  // namespace target

namespace sim {
constexpr uint32_t kTargets = 100;
constexpr uint32_t kBalls = 132;
constexpr uint32_t kRandom = 252;
}  // namespace sim

inline bool PowersEnabled() {
  return g_mod_configured.load(std::memory_order_acquire) && REXCVAR_GET(peggle2_dlc_powers);
}

inline bool OverlaysEnabled() {
  return REXCVAR_GET(peggle2_dlc_overlays);
}

inline bool MotionEnabled() {
  return REXCVAR_GET(peggle2_dlc_motion);
}

inline bool LogEnabled() {
  return REXCVAR_GET(peggle2_dlc_log);
}

// Guest memory & PPC call bridge (mirrors ChanseyIsTheBest/peggle2-nx Guest plumbing).
struct Guest {
  PPCContext& ctx;
  uint8_t* base;

  static bool Plausible(uint32_t a) { return a >= 0x40000000u && a < 0xA0000000u; }

  uint8_t u8(uint32_t a) const { return base[a]; }
  void set8(uint32_t a, uint8_t v) const { base[a] = v; }

  uint32_t u32(uint32_t a) const {
    uint32_t v;
    std::memcpy(&v, base + a, 4);
    return std::byteswap(v);
  }
  int32_t i32(uint32_t a) const { return static_cast<int32_t>(u32(a)); }
  void set32(uint32_t a, uint32_t v) const {
    v = std::byteswap(v);
    std::memcpy(base + a, &v, 4);
  }
  uint64_t u64(uint32_t a) const {
    return (static_cast<uint64_t>(u32(a)) << 32) | u32(a + 4);
  }
  float f32(uint32_t a) const { return std::bit_cast<float>(u32(a)); }
  void setf(uint32_t a, float v) const { set32(a, std::bit_cast<uint32_t>(v)); }

  uint64_t Pack(float x, float y) const {
    return (static_cast<uint64_t>(std::bit_cast<uint32_t>(x)) << 32) |
           std::bit_cast<uint32_t>(y);
  }

  PPCFunc* Lookup(uint32_t address) const {
    const rex::PPCImageInfo& image = PPCImageConfig;
    if (address - image.code_base <
        image.code_size + rex::runtime::FunctionDispatcher::kThunkReserveSize) {
      PPCFunc* const fn = *reinterpret_cast<PPCFunc**>(
          base + uint64_t(image.image_base) + image.image_size +
          uint64_t(address - image.code_base) * 2);
      if (fn) return fn;
    }
    return rex::runtime::ResolveIndirectFunction(address);
  }

  uint32_t Call(PPCFunc* fn, std::initializer_list<uint64_t> args = {}) const {
    PPCRegister* const reg[] = {&ctx.r3, &ctx.r4, &ctx.r5, &ctx.r6,
                                &ctx.r7, &ctx.r8, &ctx.r9, &ctx.r10};
    int i = 0;
    for (uint64_t a : args) {
      reg[i++]->u64 = a;
    }
    fn(ctx, base);
    return ctx.r3.u32;
  }

  uint32_t Virtual(uint32_t object, uint32_t offset,
                   std::initializer_list<uint64_t> args = {}) const {
    PPCRegister* const reg[] = {&ctx.r4, &ctx.r5, &ctx.r6, &ctx.r7,
                                &ctx.r8, &ctx.r9, &ctx.r10};
    int i = 0;
    for (uint64_t a : args) {
      reg[i++]->u64 = a;
    }
    ctx.r3.u64 = object;
    PPCFunc* fn = Lookup(u32(u32(object) + offset));
    if (fn) fn(ctx, base);
    return ctx.r3.u32;
  }

  void Floats(double a, double b = 0.0) const {
    ctx.f1.f64 = a;
    ctx.f2.f64 = b;
  }

  std::string String(uint32_t object) const {
    if (!Plausible(object)) return {};
    const uint32_t size = u32(object + 16);
    const uint32_t capacity = u32(object + 20);
    const uint32_t chars = capacity >= 16 ? u32(object) : object;
    if (!Plausible(chars) || size > 4096) return {};
    return std::string(reinterpret_cast<const char*>(base + chars), size);
  }
};

class Frame {
 public:
  Frame(const Guest& g, uint32_t bytes) : g_(g), saved_(g.ctx.r1.u32) {
    const uint32_t size = (kLinkage + bytes + 15u) & ~15u;
    const uint32_t sp = saved_ - size;
    std::memset(g.base + sp, 0, size);
    g.set32(sp, saved_);
    g.ctx.r1.u64 = sp;
    next_ = sp + kLinkage;
    end_ = sp + size;
  }
  ~Frame() { g_.ctx.r1.u64 = saved_; }
  Frame(const Frame&) = delete;
  Frame& operator=(const Frame&) = delete;

  uint32_t Alloc(uint32_t bytes) {
    const uint32_t a = next_;
    next_ += (bytes + 7u) & ~7u;
    if (next_ > end_) __builtin_trap();
    return a;
  }
  uint32_t Chars(std::string_view text) {
    const uint32_t a = Alloc(uint32_t(text.size()) + 1);
    if (!text.empty()) std::memcpy(g_.base + a, text.data(), text.size());
    return a;
  }

 private:
  static constexpr uint32_t kLinkage = 96;
  const Guest& g_;
  uint32_t saved_, next_ = 0, end_ = 0;
};

class GuestString {
 public:
  GuestString(const Guest& g, Frame& frame, std::string_view text) : g_(g) {
    const uint32_t chars = frame.Chars(text);
    address_ = frame.Alloc(32);
    g.Call(__imp__sub_8236D6A0, {address_, chars});
  }
  ~GuestString() { g_.Call(__imp__sub_82382BB8, {address_}); }
  GuestString(const GuestString&) = delete;
  GuestString& operator=(const GuestString&) = delete;
  uint32_t address() const { return address_; }

 private:
  const Guest& g_;
  uint32_t address_ = 0;
};

uint32_t Thunk(PPCFunc* fn) {
  auto* const rt = rex::Runtime::instance();
  const uint32_t addr =
      rt && rt->function_dispatcher() ? rt->function_dispatcher()->AllocateThunk(fn, 0) : 0;
  if (!addr) REXLOG_ERROR("[mm] AllocateThunk exhausted/failed; PS4 power vtables inactive");
  return addr;
}

uint32_t Permanent(const Guest& g, uint32_t bytes) {
  const uint32_t a = g.Call(__imp__sub_82369B48, {bytes});
  if (a) std::memset(g.base + a, 0, bytes);
  return a;
}

uint32_t PermanentChars(const Guest& g, std::string_view text) {
  const uint32_t a = Permanent(g, uint32_t(text.size()) + 1);
  if (a && !text.empty()) std::memcpy(g.base + a, text.data(), text.size());
  return a;
}

uint32_t CopyVtable(const Guest& g, uint32_t vtable, uint32_t slots) {
  const uint32_t a = Permanent(g, 4 + slots * 4);
  if (!a) return 0;
  std::memcpy(g.base + a, g.base + vtable - 4, 4 + slots * 4);
  return a + 4;
}

uint32_t NewClass(const Guest& g) {
  const uint32_t cls = g.Call(__imp__sub_82369B48, {48});
  if (cls) g.Call(__imp__sub_8237FEC0, {cls});
  return cls;
}

struct Property {
  const char* name;
  uint32_t kind, size;
  uint32_t offset;
};
constexpr uint32_t kInt = 6, kUint = 7, kFloat = 8;

void FinishClass(const Guest& g, uint32_t cls, const char* name, uint32_t factory,
                 uint32_t symbols, uint32_t size) {
  Frame frame(g, 128);
  const uint32_t parent = g.Call(__imp__sub_821B22E8);
  g.Virtual(cls, 24, {PermanentChars(g, name), parent, factory});
  const uint32_t system = g.Call(__imp__sub_82419708);
  if (!system) return;
  const uint32_t builder = g.Call(__imp__sub_8241C5F8, {system});
  if (!builder) return;
  GuestString text(g, frame, name);
  g.Virtual(builder, 16, {text.address(), symbols, size, 0});
}

void DeclareProperties(const Guest& g, uint32_t builder, uint32_t type, uint32_t cls, bool parent,
                       std::span<const Property> properties) {
  Frame frame(g, 128 + 128 * uint32_t(properties.size()));
  if (parent) {
    g.set32(cls + 40, type);
    g.set32(type + 120, cls);
    uint32_t base_type = 0;
    {
      GuestString text(g, frame, "MasterPower");
      const uint32_t found = g.Virtual(builder, 40, {text.address()});
      base_type = g.Virtual(found, 44);
    }
    g.Virtual(builder, 44, {type, base_type, 0});
  }
  for (const Property& p : properties) {
    const uint32_t kind = g.Virtual(builder, 24, {p.kind, p.size});
    GuestString text(g, frame, p.name);
    g.Virtual(builder, 48, {type, text.address(), p.offset, kind});
  }
}

uint32_t Simulation(const Guest& g, uint32_t self) {
  return g.Virtual(g.u32(self + power::kRules), 0);
}

void PostSound(const Guest& g, uint32_t self, uint32_t name) {
  const uint32_t board = g.u32(self + power::kBoard);
  if (!board || !name) return;
  const uint32_t audio = g.Virtual(board, 4);
  if (audio) g.Virtual(audio, 8, {name});
}

std::vector<uint32_t> Pointers(const Guest& g, uint32_t vec) {
  std::vector<uint32_t> out;
  const uint32_t begin = g.u32(vec);
  const uint32_t end = g.u32(vec + 4);
  if (!Guest::Plausible(begin) || end < begin || end - begin > 0x10000u) return out;
  out.reserve((end - begin) / 4);
  for (uint32_t a = begin; a < end; a += 4) out.push_back(g.u32(a));
  return out;
}

uint32_t Random(const Guest& g, uint32_t simulation, uint32_t n) {
  return n ? g.Call(__imp__sub_82439218, {simulation + sim::kRandom, n}) : 0;
}

float Random01(const Guest& g, uint32_t simulation) {
  return float(Random(g, simulation, 1u << 20)) / float(1u << 20);
}

struct Resource {
  const char* id;
  PPCFunc* type;
  uint32_t reference = 0;
  bool tried = false;

  uint32_t Reference(const Guest& g) {
    if (tried) return reference;
    tried = true;
    const uint32_t slot = Permanent(g, 8);
    if (!slot) return 0;
    Frame frame(g, 160);
    const uint32_t temporary = frame.Alloc(8);
    const uint32_t kind = g.Call(type);
    const uint32_t manager = g.u32(g.u32(kApp) + 1760);
    uint64_t value = 0;
    {
      GuestString text(g, frame, id);
      const uint32_t found =
          g.Call(__imp__sub_8238A088, {temporary, manager, kind, text.address(), 1});
      value = g.u64(found);
    }
    g.Call(__imp__sub_8214FC30, {slot, value});
    g.Call(__imp__sub_8214FC30, {temporary, 0});
    if (!value) {
      REXLOG_WARN("[mm] Archive lacks resource '{}'; related effect omitted", id);
      return 0;
    }
    reference = slot;
    return reference;
  }
};

bool HasResource(const Guest& g, PPCFunc* type, std::string_view id) {
  const uint32_t app = g.u32(kApp);
  if (!Guest::Plausible(app)) return false;
  const uint32_t manager = g.u32(app + 1760);
  if (!Guest::Plausible(manager)) return false;
  Frame frame(g, 224);
  const uint32_t temporary = frame.Alloc(8);
  const uint32_t kind = g.Call(type);
  uint64_t value = 0;
  {
    GuestString text(g, frame, id);
    const uint32_t found =
        g.Call(__imp__sub_8238A088, {temporary, manager, kind, text.address(), 1});
    value = g.u64(found);
  }
  g.Call(__imp__sub_8214FC30, {temporary, 0});
  return value != 0;
}

uint32_t PopAnimOf(const Guest& g, uint32_t ref) {
  return ref ? g.Call(__imp__sub_8215A1C0, {ref}) : 0;
}
uint32_t EffectOf(const Guest& g, uint32_t ref) {
  return ref ? g.Call(__imp__sub_82153120, {ref}) : 0;
}
uint32_t ImageOf(const Guest& g, uint32_t ref) {
  if (!ref) return 0;
  const uint32_t mgr = g.Call(__imp__sub_82399DC0);
  const uint32_t img = g.Call(__imp__sub_8214F248, {mgr, ref});
  if (!img) return 0;
  return (g.Call(__imp__sub_82153480, {img}) & 0xFFu) ? img : 0;
}

constexpr uint32_t kAnimRate = 172;
constexpr uint32_t kAnimFinished = 208;
constexpr uint32_t kEffectEmits = 3037;
constexpr uint32_t kGraphicsMode = 600;
constexpr uint32_t kGraphicsColorize = 604;

uint32_t NewAnim(const Guest& g, uint32_t popanim) {
  if (!popanim) return 0;
  const uint32_t mem = g.Call(__imp__sub_82369B48, {212});
  return mem ? g.Call(__imp__sub_8218CF10, {mem, 0, popanim}) : 0;
}
void DeleteAnim(const Guest& g, uint32_t anim) {
  if (anim) g.Virtual(anim, 36, {1});
}
bool PlayAnim(const Guest& g, uint32_t anim, std::string_view label, bool loop) {
  if (!anim) return false;
  Frame frame(g, 128);
  const uint32_t options = frame.Alloc(8);
  g.set8(options + 4, loop ? 1 : 0);
  g.set8(options + 5, 1);
  GuestString text(g, frame, label);
  return (g.Call(__imp__sub_8218D7C8, {anim, text.address(), options}) & 0xFFu) != 0;
}
void TickAnim(const Guest& g, uint32_t anim) {
  if (anim) g.Virtual(anim, 40);
}
void AdvanceAnim(const Guest& g, uint32_t anim, float dt) {
  if (!anim) return;
  g.Floats(double(dt));
  g.Virtual(anim, 44);
}
void DrawAnim(const Guest& g, uint32_t anim, uint32_t graphics, float x, float y) {
  if (!anim) return;
  const uint32_t popanim = g.u32(anim + 152);
  if (!popanim) return;
  g.set32(popanim + 68, uint32_t(int32_t(x)));
  g.set32(popanim + 72, uint32_t(int32_t(y)));
  g.Call(__imp__sub_8218D2A8, {anim, graphics});
}

float ArtScale(const Guest& g) {
  return float(double(g.i32(g.u32(kApp) + 2248)) * 0.000434028);
}

struct Geometry {
  int x = 0, y = 0, w = 0, h = 0;
  float origin_x = 0.0f, origin_y = 0.0f, scale = 1.0f;
};

Geometry BoardGeometry(const Guest& g, uint32_t simulation) {
  Geometry out;
  const uint32_t adapter = g.u32(simulation + 60);
  if (!adapter) return out;
  if (const uint32_t rect = g.Virtual(adapter, 4)) {
    out.x = g.i32(rect);
    out.y = g.i32(rect + 4);
    out.w = g.i32(rect + 8);
    out.h = g.i32(rect + 12);
  }
  Frame frame(g, 16);
  const uint32_t buf = frame.Alloc(8);
  g.ctx.r3.u64 = buf;
  g.ctx.r4.u64 = adapter;
  if (PPCFunc* fn = g.Lookup(g.u32(g.u32(adapter) + 8))) fn(g.ctx, g.base);
  const uint32_t origin = g.ctx.r3.u32;
  if (Guest::Plausible(origin)) {
    out.origin_x = g.f32(origin);
    out.origin_y = g.f32(origin + 4);
  }
  out.scale = g.f32(adapter + 256);
  return out;
}

void SpawnEffect(const Guest& g, uint32_t simulation, uint32_t effect, float x, float y,
                 float scale) {
  if (!effect) return;
  const uint32_t adapter = g.u32(simulation + 60);
  const uint32_t inst = g.Virtual(adapter, 84, {effect});
  if (!inst) return;
  g.setf(inst + 3044, x);
  g.setf(inst + 3048, y);
  g.setf(inst + 3056, scale);
}

uint32_t CloneEffect(const Guest& g, uint32_t effect) {
  if (!effect) return 0;
  const uint32_t inst = g.Call(__imp__sub_823B54F0, {effect});
  if (inst) g.set32(inst + 3032, 0);
  return inst;
}
void DeleteEffect(const Guest& g, uint32_t effect) {
  if (effect) g.Virtual(effect, 8, {1});
}
void DrawEffect(const Guest& g, uint32_t effect, uint32_t graphics, float x, float y, float scale) {
  if (!effect) return;
  const float s = scale * ArtScale(g);
  const float matrix[9] = {s, 0.0f, x, 0.0f, s, y, 0.0f, 0.0f, 1.0f};
  for (int i = 0; i < 9; ++i) g.setf(effect + 2952 + 4 * i, matrix[i]);
  g.Call(__imp__sub_823A6708, {effect, graphics});
}

void SetColor(const Guest& g, uint32_t graphics, int r, int grn, int b, int a) {
  Frame frame(g, 16);
  const uint32_t color = frame.Alloc(16);
  g.set32(color, uint32_t(r));
  g.set32(color + 4, uint32_t(grn));
  g.set32(color + 8, uint32_t(b));
  g.set32(color + 12, uint32_t(a));
  g.Call(__imp__sub_823BE5A8, {graphics, color});
}
void FillRect(const Guest& g, uint32_t graphics, int x, int y, int w, int h) {
  g.Call(__imp__sub_823BF748,
         {graphics, uint64_t(int64_t(x)), uint64_t(int64_t(y)), uint64_t(int64_t(w)),
          uint64_t(int64_t(h))});
}
void DrawQuad(const Guest& g, uint32_t graphics, uint32_t image, const float (&corners)[4][2]) {
  if (!image) return;
  Frame frame(g, 6 * 32);
  const uint32_t vertices = frame.Alloc(6 * 32);
  static constexpr int kOrder[6] = {0, 1, 2, 2, 3, 0};
  static constexpr float kUV[4][2] = {{0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 1.0f}};
  for (int i = 0; i < 6; ++i) {
    const uint32_t v = vertices + 32 * i;
    g.setf(v, corners[kOrder[i]][0]);
    g.setf(v + 4, corners[kOrder[i]][1]);
    g.setf(v + 12, 1.0f);
    g.setf(v + 24, kUV[kOrder[i]][0]);
    g.setf(v + 28, kUV[kOrder[i]][1]);
  }
  g.Call(__imp__sub_823BDD98, {graphics, image, vertices, 2});
}

uint32_t NewCurve(const Guest& g, std::string_view data) {
  const uint32_t curve = Permanent(g, 192);
  if (!curve) return 0;
  Frame frame(g, 192);
  GuestString text(g, frame, data);
  g.Call(__imp__sub_823E6680, {curve, text.address(), 0});
  return curve;
}
float CurveAt(const Guest& g, uint32_t curve, float input) {
  if (!curve) return input;
  g.ctx.f1.f64 = double(input);
  g.Call(__imp__sub_823E5EC8, {curve});
  return float(g.ctx.f1.f64);
}

bool IsMultiplayer(const Guest& g, uint32_t self) {
  return (g.Virtual(g.u32(self + power::kRules), 40) & 0xFFu) != 0;
}
int GameState(const Guest& g, uint32_t self) {
  const uint32_t rules = g.u32(self + power::kRules);
  constexpr uint32_t kGameRulesInterface = 0x820D6728u;
  return rules && g.u32(rules) == kGameRulesInterface ? g.i32(rules + 1032) : -1;
}
bool InFever(const Guest& g, uint32_t self) { return GameState(g, self) == 6; }

void AwardStyleShot(const Guest& g, uint32_t self, std::string_view name, int points, float wx,
                    float wy) {
  const uint32_t list = g.u32(g.u32(self + power::kRules) + 608);
  if (!list) return;
  Frame frame(g, 192);
  const uint32_t award = frame.Alloc(48);
  {
    GuestString text(g, frame, name);
    g.Call(__imp__sub_821D4E18,
           {award, g.Pack(wx, wy), text.address(), uint64_t(int64_t(points))});
  }
  g.Call(__imp__sub_821D4F30, {list, award});
}

// Overlay mesh renderer for Windy ultraviolet punch-out and Jimmy spotlights.
struct Overlay {
  int w = 0, h = 0;
  uint32_t image = 0;
  bool one_texel = false;
  int r = 255, green = 255, b = 255;
  float alpha = 1.0f;
  int points = 0;
  float point[8][2] = {};
  float size = 0.075f, edge = 0.01f;
  bool spots = false;
  float anchor[2][2] = {}, aim[2][2] = {};
  float spot_width = 0.99f;
};

constexpr int kCellsX = 12, kCellsY = 8, kOverlayDepth = 3;
constexpr float kOverlayTol = 0.03f;
constexpr uint32_t kMaxOverlayTriangles = 3200;
constexpr uint32_t kOverlayVertexBytes = 32;
uint32_t g_overlay_vertices = 0;

struct OverlayEval {
  const Overlay& o;
  float tan_half = 0.0f, inv_width = 0.0f, inv_edge = 0.0f, reach = 0.0f;
  float axis[2][2] = {};
  explicit OverlayEval(const Overlay& overlay) : o(overlay) {
    inv_edge = o.edge > 0.0f ? 0.5f / o.edge : 0.0f;
    reach = o.size + 2.0f * o.edge;
    if (o.spots) {
      const float sw = std::clamp(o.spot_width, 0.01f, 0.9999f);
      tan_half = std::sqrt(1.0f - sw * sw) / sw;
      inv_width = 1.0f / (1.0f - sw);
      for (int i = 0; i < 2; ++i) {
        const float dx = o.aim[i][0] - o.anchor[i][0], dy = o.aim[i][1] - o.anchor[i][1];
        const float len = std::hypot(dx, dy);
        axis[i][0] = len > 0.0f ? dx / len : 0.0f;
        axis[i][1] = len > 0.0f ? dy / len : -1.0f;
      }
    }
  }
  float Alpha(float u, float v) const {
    float punch = 1.0f;
    for (int i = 0; i < o.points; ++i) {
      const float d = std::hypot(u - o.point[i][0], v - o.point[i][1]);
      punch = std::min(punch, (d - o.size) * inv_edge);
    }
    punch = std::clamp(punch * o.alpha, 0.0f, 1.0f);
    if (!o.spots) return punch;
    float spot = 1.0f;
    for (int i = 0; i < 2; ++i) {
      const float x = u - o.anchor[i][0], y = v - o.anchor[i][1];
      const float len = std::hypot(x, y);
      if (len <= 0.0f) continue;
      const float c = std::fabs((x * axis[i][0] + y * axis[i][1]) / len);
      if (c > o.spot_width) spot = std::min(spot, (1.0f - c) * inv_width);
    }
    spot = std::clamp(spot * o.alpha, 0.0f, 1.0f);
    return o.points ? 1.0f - (1.0f - spot) * (1.0f - punch) : spot;
  }
  bool Varies(float cu, float cv, float hu, float hv) const {
    for (int i = 0; i < o.points; ++i) {
      const float dx = std::fabs(cu - o.point[i][0]), dy = std::fabs(cv - o.point[i][1]);
      const float nx = std::max(dx - hu, 0.0f), ny = std::max(dy - hv, 0.0f);
      if (nx * nx + ny * ny >= reach * reach) continue;
      const float fx = dx + hu, fy = dy + hv;
      if (fx * fx + fy * fy > o.size * o.size) return true;
    }
    if (o.spots) {
      const float radius = std::hypot(hu, hv);
      for (int i = 0; i < 2; ++i) {
        const float x = cu - o.anchor[i][0], y = cv - o.anchor[i][1];
        const float along = std::fabs(x * axis[i][0] + y * axis[i][1]);
        const float across = std::fabs(x * axis[i][1] - y * axis[i][0]);
        if (across <= (along + radius) * tan_half + radius * 1.02f) return true;
      }
    }
    return false;
  }
};

struct OverlayWriter {
  const Guest& g;
  const OverlayEval& eval;
  uint32_t next, triangles = 0, rgb;
  float w, h;
  void Vertex(float u, float v, float alpha) {
    g.setf(next, u * w);
    g.setf(next + 4, v * h);
    g.set32(next + 8, 0);
    g.setf(next + 12, 1.0f);
    g.set32(next + 16, (uint32_t(alpha * 255.0f + 0.5f) << 24) | rgb);
    g.set32(next + 20, 0);
    g.setf(next + 24, eval.o.one_texel ? 0.5f : u);
    g.setf(next + 28, eval.o.one_texel ? 0.5f : v);
    next += kOverlayVertexBytes;
  }
  void Cell(float u0, float v0, float u1, float v1, float a, float b, float c, float d) {
    if ((a <= 0.0f && b <= 0.0f && c <= 0.0f && d <= 0.0f) ||
        triangles + 2 > kMaxOverlayTriangles) {
      return;
    }
    Vertex(u0, v0, a);
    Vertex(u1, v0, b);
    Vertex(u1, v1, c);
    Vertex(u1, v1, c);
    Vertex(u0, v1, d);
    Vertex(u0, v0, a);
    triangles += 2;
  }
  void Split(float u0, float v0, float u1, float v1, float a, float b, float c, float d,
             int depth) {
    const float um = (u0 + u1) * 0.5f, vm = (v0 + v1) * 0.5f;
    if (depth < kOverlayDepth && eval.Varies(um, vm, um - u0, vm - v0)) {
      const float top = eval.Alpha(um, v0), right = eval.Alpha(u1, vm);
      const float bot = eval.Alpha(um, v1), left = eval.Alpha(u0, vm);
      const float mid = eval.Alpha(um, vm);
      const auto off = [](float val, float exp) { return std::fabs(val - exp) > kOverlayTol; };
      if (off(top, (a + b) * 0.5f) || off(right, (b + c) * 0.5f) || off(bot, (c + d) * 0.5f) ||
          off(left, (d + a) * 0.5f) || off(mid, (a + b + c + d) * 0.25f)) {
        Split(u0, v0, um, vm, a, top, mid, left, depth + 1);
        Split(um, v0, u1, vm, top, b, right, mid, depth + 1);
        Split(um, vm, u1, v1, mid, right, c, bot, depth + 1);
        Split(u0, vm, um, v1, left, mid, bot, d, depth + 1);
        return;
      }
    }
    Cell(u0, v0, u1, v1, a, b, c, d);
  }
};

void DrawOverlay(const Guest& g, uint32_t graphics, const Overlay& o) {
  if (!o.image || o.w <= 0 || o.h <= 0 || o.alpha <= 0.0f) return;
  if (!g_overlay_vertices) {
    g_overlay_vertices = Permanent(g, kMaxOverlayTriangles * 3 * kOverlayVertexBytes);
  }
  if (!g_overlay_vertices) return;
  const OverlayEval eval(o);
  OverlayWriter out{
      g,
      eval,
      g_overlay_vertices,
      0,
      (uint32_t(o.r & 0xFF) << 16) | (uint32_t(o.green & 0xFF) << 8) |
          uint32_t(std::max(o.b, 1) & 0xFF),
      float(o.w),
      float(o.h)};
  const float du = 1.0f / kCellsX, dv = 1.0f / kCellsY;
  float row[kCellsX + 1], below[kCellsX + 1];
  for (int x = 0; x <= kCellsX; ++x) row[x] = eval.Alpha(x * du, 0.0f);
  for (int y = 0; y < kCellsY; ++y) {
    const float v0 = y * dv, v1 = (y + 1) * dv;
    for (int x = 0; x <= kCellsX; ++x) below[x] = eval.Alpha(x * du, v1);
    for (int x = 0; x < kCellsX; ++x) {
      out.Split(x * du, v0, (x + 1) * du, v1, row[x], row[x + 1], below[x + 1], below[x], 0);
    }
    std::memcpy(row, below, sizeof(row));
  }
  if (!out.triangles) return;
  const uint8_t colorize = g.u8(graphics + kGraphicsColorize);
  g.set8(graphics + kGraphicsColorize, 1);
  SetColor(g, graphics, o.r, o.green, o.b, 255);
  const uint32_t target = g.u32(graphics + 612);
  uint32_t clip[4];
  for (int i = 0; i < 4; ++i) clip[i] = g.u32(graphics + 32 + 4 * i);
  if (Guest::Plausible(target)) {
    g.set32(graphics + 32, 0);
    g.set32(graphics + 36, 0);
    g.set32(graphics + 40, g.u32(target + 56));
    g.set32(graphics + 44, g.u32(target + 60));
  }
  g.Call(__imp__sub_823BDD98, {graphics, o.image, g_overlay_vertices, out.triangles});
  for (int i = 0; i < 4; ++i) g.set32(graphics + 32 + 4 * i, clip[i]);
  g.set8(graphics + kGraphicsColorize, colorize);
}

// ============================================================================
// Windy — PurplePegs ("Fairy Flock")
// ============================================================================
namespace windy {

constexpr uint32_t kRendererAt = 136;
constexpr uint32_t kCfgNumPurplePegs = 140;
constexpr uint32_t kCfgSingleShot = 144, kCfgSingleShotPts = 148, kCfgSingleShotPtsMP = 152;
constexpr uint32_t kCfgMultiShot = 156, kCfgMultiShotPts = 160, kCfgMultiShotPtsMP = 164;
constexpr uint32_t kNumPurplePegs = 168;
constexpr uint32_t kObjectSize = 184;

constexpr Property kProperties[] = {
    {"mCfgNumPurplePegs", kUint, 4, kCfgNumPurplePegs},
    {"mCfgStyleShotLotsOfPurpsSingleShot", kUint, 4, kCfgSingleShot},
    {"mCfgStyleShotLotsOfPurpsSingleShotPts", kUint, 4, kCfgSingleShotPts},
    {"mCfgStyleShotLotsOfPurpsSingleShotPtsMP", kUint, 4, kCfgSingleShotPtsMP},
    {"mCfgStyleShotLotsOfPurpsMultiShot", kUint, 4, kCfgMultiShot},
    {"mCfgStyleShotLotsOfPurpsMultiShotPts", kUint, 4, kCfgMultiShotPts},
    {"mCfgStyleShotLotsOfPurpsMultiShotPtsMP", kUint, 4, kCfgMultiShotPtsMP},
    {"mNumPurplePegs", kUint, 4, kNumPurplePegs},
};

constexpr char kCurveDown[] = "b;0,1,0.01,1,~jGq    K0v+S     U#Ls]";
constexpr char kCurveUp[] = "b;0,1,0.01,1,#}(*        jq3O@ 7}NoU";
constexpr char kCurvePathTime[] = "b;0,1,0.01,1,#-#D         ~~QPU";
constexpr char kCurveKick[] = "b;0,1,0.01,1,#2{3         ~~az_";

struct Curves {
  bool made = false;
  uint32_t down = 0, up = 0, path_time = 0, kick = 0;
} g_curves;

void MakeCurves(const Guest& g) {
  if (g_curves.made || !MotionEnabled()) return;
  g_curves.made = true;
  g_curves.down = NewCurve(g, kCurveDown);
  g_curves.up = NewCurve(g, kCurveUp);
  g_curves.path_time = NewCurve(g, kCurvePathTime);
  g_curves.kick = NewCurve(g, kCurveKick);
}

struct Curve {
  float duration = 0.0f, time = 0.0f, constant = 1.0f;
  bool running = false, up = false;
  void Set(float v) {
    constant = v;
    running = false;
  }
  void Down(float seconds) {
    duration = seconds;
    time = 0.0f;
    up = false;
    running = true;
  }
  void Up(float seconds) {
    duration = seconds;
    time = 0.0f;
    up = true;
    running = true;
  }
  void Advance(float dt) {
    if (!running) return;
    time += dt;
    if (time >= duration) {
      running = false;
      constant = up ? 0.989f : 0.0f;
    }
  }
  float Value(const Guest& g) const {
    if (!running) return constant;
    const float t = duration > 0.0f ? std::min(1.0f, time / duration) : 1.0f;
    if (const uint32_t c = up ? g_curves.up : g_curves.down) return CurveAt(g, c, t);
    const float t1 = up ? 0.878f : 0.444f;
    const float y0 = up ? 0.0f : 1.0f, y1 = up ? 0.856f : 0.144f, y2 = up ? 0.989f : 0.0f;
    const auto ease = [](float x) { return x * x * (3.0f - 2.0f * x); };
    return t < t1 ? y0 + (y1 - y0) * ease(t / t1) : y1 + (y2 - y1) * ease((t - t1) / (1.0f - t1));
  }
};

struct Path {
  std::vector<float> time, px, py, cx, cy;
  void Clear() {
    time.clear();
    px.clear();
    py.clear();
    cx.clear();
    cy.clear();
  }
  void Evaluate(float t, float& x, float& y) const {
    const size_t n = time.size();
    if (n < 2) return;
    if (t <= time[0]) {
      x = px[0];
      y = py[0];
      return;
    }
    if (t >= time[n - 1]) {
      x = px[n - 1];
      y = py[n - 1];
      return;
    }
    size_t i = 0;
    while (i + 2 < n && time[i + 1] <= t) ++i;
    const float span = time[i + 1] - time[i];
    const float u = span > 0.0f ? (t - time[i]) / span : 0.0f;
    const auto cubic = [u](float p0, float c0, float c1, float p1) {
      const float a = p1 - 3.0f * c1 + 3.0f * c0 - p0;
      const float b = 3.0f * c1 - 6.0f * c0 + 3.0f * p0;
      const float c = 3.0f * c0 - 3.0f * p0;
      return ((a * u + b) * u + c) * u + p0;
    };
    x = cubic(px[i], cx[2 * i], cx[2 * i + 1], px[i + 1]);
    y = cubic(py[i], cy[2 * i], cy[2 * i + 1], py[i + 1]);
  }
};

struct Fairy {
  uint32_t source = 0, target = 0;
  float x = 0.0f, y = 0.0f;
  Path path;
  float delay = 0.0f, state_time = 0.0f, path_time = 0.0f, path_duration = 0.0f;
  int state = 0;
  bool is_new = true;
  uint32_t anim = 0, trail = 0;
  float rate = 1.0f;
};

struct State {
  int fx_state = 0;
  float timer = 0.0f;
  Curve a, b;
  std::vector<uint32_t> pending;
  std::vector<Fairy> fairies;
  uint32_t hits_this_shot = 0, hits_total = 0;
  State() {
    a.Set(1.0f);
    b.Set(0.0f);
  }
};

std::recursive_mutex g_mutex;
std::unordered_map<uint32_t, State> g_states;
uint32_t g_class = 0, g_vtable = 0, g_renderer_vtable = 0, g_factory = 0, g_symbols = 0;
uint32_t g_sound_spawn = 0, g_sound_hit = 0;
Resource g_butterfly{"POPANIM_MASTERS_WENDY_BUTTER_FLY", __imp__sub_82168D48};
Resource g_screen{"IMAGE_MASTERS_WENDY_ULTRAVIOLET_SCREEN", __imp__sub_8214F1B0};

State& StateOf(uint32_t self) { return g_states[self]; }
bool Alive(const std::vector<uint32_t>& targets, uint32_t target) {
  return target && std::find(targets.begin(), targets.end(), target) != targets.end();
}

void Purple(const Guest& g, uint32_t self, uint32_t target) {
  if (g.i32(target + target::kState) == 0) g.set32(target + target::kState, 1);
  if (g.i32(target + target::kType) == 2) return;
  g.set32(target + target::kType, 2);
  g.set32(target + target::kFlags, g.u32(target + target::kFlags) & ~0x0Bu);
  PostSound(g, self, g_sound_spawn);
}

uint32_t PickTarget(const Guest& g, uint32_t self, const State& s) {
  const uint32_t sim = Simulation(g, self);
  Frame frame(g, 32);
  const uint32_t copy = frame.Alloc(16);
  g.Call(__imp__sub_821513E0, {copy, sim + sim::kTargets});
  g.Call(__imp__sub_8223AEA8, {sim, copy});
  uint32_t found = 0;
  for (uint32_t t : Pointers(g, copy)) {
    if (g.i32(t + target::kType) != 0 || g.i32(t + target::kState) > 1) continue;
    if (!(g.u32(t + target::kFlags) & 4)) continue;
    if (std::any_of(s.fairies.begin(), s.fairies.end(),
                    [t](const Fairy& f) { return f.target == t; })) {
      continue;
    }
    found = t;
    break;
  }
  if (const uint32_t storage = g.u32(copy)) g.Call(__imp__sub_825EE8C0, {storage});
  return found;
}

void SetPath(const Guest& g, uint32_t sim, Fairy& f, float to_x, float to_y,
             const float* velocity) {
  Path& p = f.path;
  p.Clear();
  f.path_time = 0.0f;
  p.px.push_back(f.x);
  p.py.push_back(f.y);
  p.time.push_back(0.0f);
  if (!MotionEnabled()) {
    const float dx = to_x - f.x, dy = to_y - f.y;
    f.path_duration = std::max(
        1.0f, std::pow(std::hypot(dx, dy) / 70.0f * (1.0f + 0.2f * Random01(g, sim)), 0.75f));
    p.px.push_back(to_x);
    p.py.push_back(to_y);
    p.time.push_back(f.path_duration);
    p.cx = {f.x + dx / 3.0f, f.x + dx * 2.0f / 3.0f};
    p.cy = {f.y + dy / 3.0f, f.y + dy * 2.0f / 3.0f};
    return;
  }
  int first = 0;
  float base = 0.0f;
  if (velocity && std::isfinite(velocity[0]) && std::isfinite(velocity[1])) {
    float dx = velocity[0], dy = velocity[1];
    const float len = std::hypot(dx, dy);
    const float reach = std::clamp(len * 15.0f, 15.0f, 30.0f);
    if (len != 0.0f) {
      dx /= len;
      dy /= len;
    }
    for (int i = 1; i < 5; ++i) {
      const float c = g_curves.kick ? CurveAt(g, g_curves.kick, float(i) * 0.25f)
                                    : float(i) * 0.25f;
      p.px.push_back(f.x + c * dx * reach);
      p.py.push_back(f.y + c * dy * reach);
      p.time.push_back(float(i) * 0.7f * 0.25f);
    }
    first = 4;
    base = 0.7f;
  }
  const float sx = p.px[first], sy = p.py[first];
  const float dx = to_x - sx, dy = to_y - sy;
  const float dist = std::hypot(dx, dy);
  const float dur =
      base +
      std::max(1.0f,
               std::pow(dist * (1.0f / 70.0f) * (1.0f + 0.2f * Random01(g, sim)), 0.75f));
  const int count = int(float(first) + std::min(512.0f, std::max(1.0f, dist * 0.1f) + 1.0f));
  const int last = count - 1;
  p.px.resize(count, 0.0f);
  p.py.resize(count, 0.0f);
  p.time.resize(count, 0.0f);
  p.px[last] = to_x;
  p.py[last] = to_y;
  p.time[last] = dur;
  p.cx.assign(size_t(2 * last), 0.0f);
  p.cy.assign(size_t(2 * last), 0.0f);
  const float nx = dist > 0.0f ? -dy / dist : 0.0f;
  const float ny = dist > 0.0f ? dx / dist : 0.0f;
  const float step = 1.0f / float(last);
  int side = (std::rand() & 1) ^ 1;
  for (int i = 0; i < count; ++i) {
    float along = std::max(0.0f, step * float(i - first));
    if (i > first && i < last) {
      along = std::clamp(along + step * 0.05f * Random01(g, sim), 0.0f, 1.0f);
      p.px[i] = sx + dx * along;
      p.py[i] = sy + dy * along;
      p.time[i] = base + along * (dur - base);
    }
    if (i == 0) continue;
    const float r1 = Random01(g, sim), r2 = Random01(g, sim);
    const float off = (r1 + 1.0f) * (side ? -1.0f : 1.0f);
    const float k1 = r2 * 0.02f + 0.04f;
    p.cx[2 * (i - 1)] = nx * off + p.px[i - 1] + dx * k1 * along;
    p.cy[2 * (i - 1)] = ny * off + p.py[i - 1] + dy * k1 * along;
    const float k2 = -(Random01(g, sim) * 0.02f + 0.04f);
    side ^= 1;
    p.cx[2 * (i - 1) + 1] = nx * off + p.px[i] + dx * k2 * along;
    p.cy[2 * (i - 1) + 1] = ny * off + p.py[i] + dy * k2 * along;
  }
  f.path_duration = dur;
}

void PathPosition(const Guest& g, const Fairy& f, float ahead, float& x, float& y) {
  if (f.path_duration <= 0.0f || f.path_time >= f.path_duration) return;
  const float prog = std::clamp((f.path_time + ahead) / f.path_duration, 0.0f, 1.0f);
  const float eased = g_curves.path_time ? CurveAt(g, g_curves.path_time, prog)
                                         : prog * prog * (3.0f - 2.0f * prog);
  f.path.Evaluate(eased * f.path_duration, x, y);
}

void SetRate(const Guest& g, const Fairy& f, float factor) {
  if (f.anim) g.setf(f.anim + kAnimRate, f.rate * factor);
}
void Release(const Guest& g, Fairy& f) {
  DeleteAnim(g, f.anim);
  DeleteEffect(g, f.trail);
  f.anim = f.trail = 0;
}

void FlyAway(const Guest& g, uint32_t sim, Fairy& f, const float* velocity) {
  const Geometry board = BoardGeometry(g, sim);
  const float w = board.scale > 0.0f ? float(board.w) / board.scale : 0.0f;
  const float h = board.scale > 0.0f ? float(board.h) / board.scale : 0.0f;
  float angle = -1.5707963f + Random01(g, sim) * 3.1415927f * 0.26f;
  if (f.x < w * 0.5f) angle -= 0.8168f;
  SetPath(g, sim, f, w * 0.5f + 0.875f * w * std::cos(angle),
          h * 0.5f + 0.875f * h * std::sin(angle), velocity);
  f.target = 0;
  f.state = 4;
  SetRate(g, f, 4.0f);
}

void SpawnFairies(const Guest& g, uint32_t self, State& s, uint32_t source,
                  const std::vector<uint32_t>& targets) {
  if (!Alive(targets, source)) return;
  const uint32_t count = std::min<uint32_t>(g.u32(self + kCfgNumPurplePegs), 32);
  const float sx = g.f32(source + 20), sy = g.f32(source + 24);
  const uint32_t sim = Simulation(g, self);
  const Geometry board = BoardGeometry(g, sim);
  SpawnEffect(g, sim, EffectOf(g, kPurpleSparklesEffect), board.origin_x + sx * board.scale,
              board.origin_y + sy * board.scale, 2.0f);
  const uint32_t popanim = PopAnimOf(g, g_butterfly.Reference(g));
  const uint32_t trail = EffectOf(g, kFairyTrailEffect);
  for (uint32_t i = 0; i < count; ++i) {
    Fairy f;
    f.source = source;
    const float angle = 6.2831853f * float(i) / float(count);
    f.x = sx + 23.0f * std::cos(angle);
    f.y = sy + 23.0f * std::sin(angle);
    f.delay = float(i) / float(count) * 0.35f;
    f.rate = 0.75f + 0.5f * Random01(g, sim);
    f.anim = NewAnim(g, popanim);
    f.trail = CloneEffect(g, trail);
    s.fairies.push_back(std::move(f));
  }
}

void SetFxState(const Guest& g, uint32_t self, State& s, int state,
                const std::vector<uint32_t>& targets) {
  s.fx_state = state;
  if (state == 1) {
    s.a.Down(0.5f);
    s.b.Up(0.25f);
    for (uint32_t src : s.pending) SpawnFairies(g, self, s, src, targets);
    s.pending.clear();
  } else if (state == 3) {
    s.a.Up(0.5f);
    s.b.Down(0.5f);
  } else if (state == 0) {
    s.a.Set(1.0f);
    s.b.Set(0.0f);
  }
}

void Leave(const Guest& g, Fairy& f) {
  f.state = 5;
  f.state_time = 0.0f;
  if (f.trail) g.set8(f.trail + kEffectEmits, 0);
  SetRate(g, f, 1.0f);
  if (!PlayAnim(g, f.anim, "out", false)) f.state_time = 2.0f;
}

void UpdateFairy(const Guest& g, uint32_t self, State& s, Fairy& f, uint32_t sim,
                 const std::vector<uint32_t>& targets) {
  f.state_time += kTick;
  if (f.state >= 2) f.path_time += kTick;
  switch (f.state) {
    case 0:
      if (f.state_time > f.delay) {
        f.state = 1;
        f.state_time = 0.0f;
        PlayAnim(g, f.anim, "fly", true);
        SetRate(g, f, 1.0f);
      }
      break;
    case 1:
      if (f.state_time > 0.35f) {
        const uint32_t t = PickTarget(g, self, s);
        if (t) {
          f.target = t;
          SetPath(g, sim, f, g.f32(t + 20), g.f32(t + 24), nullptr);
          f.state = 2;
          SetRate(g, f, 4.0f);
        } else {
          FlyAway(g, sim, f, nullptr);
        }
        f.state_time = 0.0f;
      }
      break;
    case 2:
      if (f.path_time >= f.path_duration) {
        if (Alive(targets, f.target)) Purple(g, self, f.target);
        f.state = 3;
        f.state_time = 0.0f;
        PlayAnim(g, f.anim, "idle", true);
        SetRate(g, f, 1.0f);
      }
      break;
    case 3:
      if (!Alive(targets, f.target) || g.i32(f.target + target::kState) == 2) Leave(g, f);
      break;
    case 4:
      if (f.path_time >= f.path_duration) Leave(g, f);
      break;
    case 5:
      if (!f.anim || g.u8(f.anim + kAnimFinished) || f.state_time > 1.0f) {
        Release(g, f);
        f.state = 6;
      }
      break;
    default:
      break;
  }
  if (f.state == 2 || f.state == 4) {
    PathPosition(g, f, 0.0f, f.x, f.y);
  } else if (f.state == 3 && Alive(targets, f.target)) {
    f.x = g.f32(f.target + 20);
    f.y = g.f32(f.target + 24);
  }
}

REX_FUNC(WindyClass) { ctx.r3.u64 = g_class; }
REX_FUNC(WindyNotAbstract) { ctx.r3.u64 = 0; }
REX_FUNC(WindyDestroy) {
  const Guest g{ctx, base};
  const uint32_t self = ctx.r3.u32, flags = ctx.r4.u32;
  {
    std::lock_guard<std::recursive_mutex> lock(g_mutex);
    if (auto it = g_states.find(self); it != g_states.end()) {
      for (Fairy& f : it->second.fairies) Release(g, f);
      g_states.erase(it);
    }
  }
  g.set32(self + kRendererAt, power::kRendererVtable);
  g.Call(__imp__sub_822B7AB8, {self});
  if (flags & 1u) g.Call(__imp__sub_825EE8C0, {self});
  ctx.r3.u64 = self;
}
REX_FUNC(WindyTimeScale) {
  const Guest g{ctx, base};
  std::lock_guard<std::recursive_mutex> lock(g_mutex);
  ctx.f1.f64 = double(StateOf(ctx.r3.u32).a.Value(g));
}
REX_FUNC(WindyDoPower) {
  const Guest g{ctx, base};
  const uint32_t self = ctx.r3.u32, target = ctx.r4.u32;
  if (!target) return;
  const std::vector<uint32_t> targets = Pointers(g, Simulation(g, self) + sim::kTargets);
  std::lock_guard<std::recursive_mutex> lock(g_mutex);
  State& s = StateOf(self);
  s.pending.push_back(target);
  if (s.a.Value(g) == 0.0f) {
    s.fx_state = 2;
    s.timer = 0.0f;
  } else {
    SetFxState(g, self, s, 1, targets);
  }
}
REX_FUNC(WindyUpdate) {
  const Guest g{ctx, base};
  const uint32_t self = ctx.r3.u32;
  if (g.i32(self + power::kTurns) >= 0) g.set32(self + power::kTurns, uint32_t(-1));
  if (g.i32(self + power::kState) == 0) g.set32(self + power::kState, 2);
  std::lock_guard<std::recursive_mutex> lock(g_mutex);
  State& s = StateOf(self);
  if (s.fx_state == 0 && s.fairies.empty()) return;
  const uint32_t sim = Simulation(g, self);
  const std::vector<uint32_t> targets = Pointers(g, sim + sim::kTargets);
  s.a.Advance(kTick);
  s.b.Advance(kTick);
  s.timer += kTick;
  switch (s.fx_state) {
    case 1:
      if (!s.a.running) s.fx_state = 2;
      break;
    case 2:
      if (std::all_of(s.fairies.begin(), s.fairies.end(), [](const Fairy& f) {
            return f.path_duration == 0.0f || f.path_time >= f.path_duration;
          })) {
        SetFxState(g, self, s, 3, targets);
      }
      break;
    case 3:
      if (!s.a.running) {
        for (Fairy& f : s.fairies) f.is_new = false;
        SetFxState(g, self, s, 0, targets);
      }
      break;
    default:
      break;
  }
  for (size_t i = 0; i < s.fairies.size(); ++i) {
    UpdateFairy(g, self, s, s.fairies[i], sim, targets);
  }
  std::erase_if(s.fairies, [](const Fairy& f) { return f.state == 6; });
}
REX_FUNC(WindyTargetHit) {
  const Guest g{ctx, base};
  const uint32_t self = ctx.r3.u32, target = ctx.r4.u32, by = ctx.r5.u32;
  if (!target) return;
  std::lock_guard<std::recursive_mutex> lock(g_mutex);
  State& s = StateOf(self);
  auto it = std::find_if(s.fairies.begin(), s.fairies.end(), [target](const Fairy& x) {
    return x.target == target && x.state >= 2 && x.state <= 3;
  });
  if (it == s.fairies.end()) return;
  const uint32_t sim = Simulation(g, self);
  Purple(g, self, target);
  const bool mp = IsMultiplayer(g, self);
  const float x = g.f32(target + 20), y = g.f32(target + 24);
  const uint32_t single = g.u32(self + kCfgSingleShot), multi = g.u32(self + kCfgMultiShot);
  if (single && ++s.hits_this_shot >= single) {
    s.hits_this_shot -= single;
    AwardStyleShot(g, self, "StyleShotLotsOfPurpsSingleShot",
                   g.i32(self + (mp ? kCfgSingleShotPtsMP : kCfgSingleShotPts)), x, y);
  }
  if (multi && ++s.hits_total >= multi) {
    s.hits_total -= multi;
    AwardStyleShot(g, self, "StyleShotLotsOfPurpsMultiShot",
                   g.i32(self + (mp ? kCfgMultiShotPtsMP : kCfgMultiShotPts)), x, y);
  }
  PostSound(g, self, g_sound_hit);
  const uint32_t body = Guest::Plausible(by) ? g.u32(by + 44) : 0;
  const float vel[2] = {Guest::Plausible(body) ? g.f32(body + 8) : 0.0f,
                        Guest::Plausible(body) ? g.f32(body + 12) : 0.0f};
  FlyAway(g, sim, *it, Guest::Plausible(body) ? vel : nullptr);
}
REX_FUNC(WindyBallFired) {
  const uint32_t self = ctx.r3.u32;
  __imp__sub_822B7D28(ctx, base);
  std::lock_guard<std::recursive_mutex> lock(g_mutex);
  StateOf(self).hits_this_shot = 0;
}
REX_FUNC(WindyBusy) {
  std::lock_guard<std::recursive_mutex> lock(g_mutex);
  const State& s = StateOf(ctx.r3.u32 - kRendererAt);
  const bool busy = !s.pending.empty() || s.fx_state != 0 ||
                    std::any_of(s.fairies.begin(), s.fairies.end(),
                                [](const Fairy& f) { return f.state < 3; });
  ctx.r3.u64 = busy ? 1 : 0;
}
REX_FUNC(WindyDrawDim) {
  const Guest g{ctx, base};
  const uint32_t self = ctx.r3.u32 - kRendererAt, graphics = ctx.r4.u32;
  float dim = 0.0f;
  {
    std::lock_guard<std::recursive_mutex> lock(g_mutex);
    dim = StateOf(self).b.Value(g);
  }
  if (dim <= 0.0f) return;
  const Geometry board = BoardGeometry(g, Simulation(g, self));
  SetColor(g, graphics, 0, 0, 0, int(dim * 100.0f));
  FillRect(g, graphics, 0, 0, board.w, board.h);
}
REX_FUNC(WindyDrawScreen) {
  if (!OverlaysEnabled()) return;
  const Guest g{ctx, base};
  const uint32_t self = ctx.r3.u32 - kRendererAt, graphics = ctx.r4.u32;
  Overlay o;
  const Geometry board = BoardGeometry(g, Simulation(g, self));
  if (board.w <= 0 || board.h <= 0) return;
  {
    std::lock_guard<std::recursive_mutex> lock(g_mutex);
    const State& s = StateOf(self);
    o.alpha = s.b.Value(g) * 0.65f;
    if (o.alpha <= 0.0f) return;
    for (auto f = s.fairies.rbegin(); f != s.fairies.rend() && o.points < 8; ++f) {
      if (!f->is_new) continue;
      o.point[o.points][0] = f->x * board.scale / float(board.w);
      o.point[o.points][1] = f->y * board.scale / float(board.h);
      ++o.points;
    }
  }
  o.image = ImageOf(g, g_screen.Reference(g));
  o.w = board.w;
  o.h = board.h;
  o.r = 81;
  o.green = 191;
  o.b = 81;
  DrawOverlay(g, graphics, o);
}
REX_FUNC(WindyDrawFairies) {
  const Guest g{ctx, base};
  const uint32_t self = ctx.r3.u32 - kRendererAt, graphics = ctx.r4.u32;
  std::lock_guard<std::recursive_mutex> lock(g_mutex);
  const State& s = StateOf(self);
  if (s.fairies.empty()) return;
  const Geometry board = BoardGeometry(g, Simulation(g, self));
  const float art = ArtScale(g) / 0.46875f;
  const float half = 131.5f * ArtScale(g);
  for (const Fairy& f : s.fairies) {
    if (f.state < 1 || f.state > 5) continue;
    const float x = f.x * board.scale, y = f.y * board.scale;
    DrawEffect(g, f.trail, graphics, x + 30.0f * art, y - 60.0f * art, 1.0f);
    DrawAnim(g, f.anim, graphics, x - half, y - half);
  }
}
REX_FUNC(WindyRenderTick) {
  const Guest g{ctx, base};
  std::lock_guard<std::recursive_mutex> lock(g_mutex);
  for (const Fairy& f : StateOf(ctx.r3.u32 - kRendererAt).fairies) {
    if (f.state < 1) continue;
    TickAnim(g, f.anim);
    if (f.trail) g.Call(__imp__sub_823BADE8, {f.trail});
  }
}
REX_FUNC(WindyRenderFrame) {
  const Guest g{ctx, base};
  const float dt = float(ctx.f1.f64);
  std::lock_guard<std::recursive_mutex> lock(g_mutex);
  for (const Fairy& f : StateOf(ctx.r3.u32 - kRendererAt).fairies) {
    if (f.state >= 1) AdvanceAnim(g, f.anim, dt);
  }
}
REX_FUNC(WindyFactory) {
  const Guest g{ctx, base};
  MakeCurves(g);
  const uint32_t self = g.Call(__imp__sub_82369B48, {kObjectSize});
  if (self) {
    std::memset(base + self, 0, kObjectSize);
    g.Call(__imp__sub_822B78F8, {self});
    g.set32(self, g_vtable);
    g.set32(self + kRendererAt, g_renderer_vtable);
    g.set32(self + power::kRenderer, self + kRendererAt);
    g.set32(self + kCfgNumPurplePegs, 4);
    g.set32(self + kCfgSingleShot, 3);
    g.set32(self + kCfgSingleShotPts, 15000);
    g.set32(self + kCfgSingleShotPtsMP, 5000);
    g.set32(self + kCfgMultiShot, 8);
    g.set32(self + kCfgMultiShotPts, 10000);
    g.set32(self + kCfgMultiShotPtsMP, 5000);
    g.set32(self + power::kState, 2);
    g.set8(self + power::kRepeat, 1);
    g.set32(self + power::kTurns, uint32_t(-1));
  }
  ctx.r3.u64 = self;
}
REX_FUNC(WindySymbols) {
  const Guest g{ctx, base};
  DeclareProperties(g, ctx.r3.u32, ctx.r4.u32, g_class, true, kProperties);
}

void Register(const Guest& g) {
  if (g_vtable) return;
  g_vtable = CopyVtable(g, power::kVtable, power::kSlots);
  g_renderer_vtable = CopyVtable(g, power::kRendererVtable, power::kRendererSlots);
  g_factory = Thunk(WindyFactory);
  g_symbols = Thunk(WindySymbols);
  if (!g_vtable || !g_renderer_vtable || !g_factory || !g_symbols) return;
  g_windy_vtable_ea.store(g_vtable, std::memory_order_release);
  const auto slot = [&g](uint32_t idx, PPCFunc* fn) { g.set32(g_vtable + idx * 4, Thunk(fn)); };
  slot(0, WindyClass);
  slot(1, WindyNotAbstract);
  slot(2, WindyDestroy);
  slot(11, WindyTargetHit);
  slot(18, WindyTimeScale);
  slot(19, WindyUpdate);
  slot(27, WindyBallFired);
  slot(44, WindyDoPower);
  const auto draw = [&g](uint32_t idx, PPCFunc* fn) {
    g.set32(g_renderer_vtable + idx * 4, Thunk(fn));
  };
  draw(6, WindyBusy);
  draw(14, WindyDrawDim);
  draw(15, WindyDrawFairies);
  draw(16, WindyDrawScreen);
  draw(20, WindyRenderTick);
  draw(21, WindyRenderFrame);
  g_sound_spawn = PermanentChars(g, "Play_PurplePeg_Fairy_Spawn");
  g_sound_hit = PermanentChars(g, "Play_PurplePeg_Fairy_Hit");
  g_class = NewClass(g);
  if (g_class) FinishClass(g, g_class, "PurplePegs", g_factory, g_symbols, kObjectSize);
}

}  // namespace windy

// ============================================================================
// Jimmy Lightning — Extended MultiBall
// ============================================================================
namespace jimmy {

constexpr uint32_t kBallsToCreate = 140, kForce = 144, kMinAngle = 148, kMaxAngle = 152;
constexpr uint32_t kOffset = 156, kSpawnDelay = 160, kShakeRange = 164;
constexpr uint32_t kRendererAt = 136;
constexpr uint32_t kRemoveDelay = 200, kSlowdownDuration = 204, kSlowdown = 208;
constexpr uint32_t kSlowdownLookAhead = 212, kLightningDuration = 216, kFrenzyPointsSP = 220;
constexpr uint32_t kFrenzyPointsMP = 224, kFrenzyNum = 228, kFeverPointsSP = 232;
constexpr uint32_t kFeverPointsMP = 236, kObjectSize = 248;

constexpr uint32_t kClassVariable = 0x82D91E6Cu;
constexpr uint32_t kGameVtable = 0x820D49F4u;
constexpr uint32_t kGameRendererVtable = 0x820D4ACCu;
constexpr uint32_t kFactory = 0x821B4148u, kSymbols = 0x821B24B0u;

constexpr Property kProperties[] = {
    {"m_iRemoveDelay", kInt, 4, kRemoveDelay},
    {"m_fSlowdownDuration", kFloat, 4, kSlowdownDuration},
    {"m_fSlowdown", kFloat, 4, kSlowdown},
    {"m_iSlowdownLookAhead", kInt, 4, kSlowdownLookAhead},
    {"m_fLightningDuration", kFloat, 4, kLightningDuration},
    {"m_FrenzyStylePointsSP", kInt, 4, kFrenzyPointsSP},
    {"m_FrenzyStylePointsMP", kInt, 4, kFrenzyPointsMP},
    {"m_FrenzyStyleNum", kInt, 4, kFrenzyNum},
    {"m_FeverStylePointsSP", kInt, 4, kFeverPointsSP},
    {"m_FeverStylePointsMP", kInt, 4, kFeverPointsMP},
};

constexpr char kFrenzyStyleName[] = "StyleShotFreeBallFrenzy_DLC3";
constexpr char kFeverStyleName[] = "StyleShotMultiballMadness_DLC3";
constexpr int kDimAlpha = 128;

struct Pending {
  int spawn_delay, remove_delay;
  float peg_x, peg_y, ball_x, ball_y;
  uint32_t target;
};
struct Removal {
  uint32_t target;
  int delay;
};
struct Lightning {
  float x, y, life;
  int frame;
};
struct State {
  std::vector<Pending> pending;
  std::vector<Removal> removals;
  std::vector<Lightning> lightnings;
  int bucket_count = 0;
  float slow_hold = -1.0f, miss_timer = 99999.0f;
  bool slow_latched = false, sound_on = false;
  bool fever = false, fever_seen = false;
  uint32_t tracked_ball = 0;
  float last_x = 0.0f, last_y = 0.0f, last_vx = 0.0f, last_vy = 0.0f;
  float step = 0.0f, gravity = 0.0f, width = 0.0f;
  float spot_angle = 0.0f;
  int spot_direction = 1;
};
struct Peg {
  float x, y;
  uint32_t address;
  bool power;
};
constexpr int kMaxPegs = 512;
constexpr float kContact = 3.4f, kBounce = 0.81f, kBallRadius = 1.7f;

std::recursive_mutex g_mutex;
std::unordered_map<uint32_t, State> g_states;
uint32_t g_vtable = 0, g_renderer_vtable = 0;
uint32_t g_sound_slow = 0, g_sound_stop = 0;
Resource g_power_effect{"PIEFFECT_PI_JIMMY_POWER", __imp__sub_8238CDF8};
Resource g_lightning[4] = {{"IMAGE_JIMMY_LIGHTNING1", __imp__sub_8214F1B0},
                           {"IMAGE_JIMMY_LIGHTNING2", __imp__sub_8214F1B0},
                           {"IMAGE_JIMMY_LIGHTNING3", __imp__sub_8214F1B0},
                           {"IMAGE_JIMMY_LIGHTNING4", __imp__sub_8214F1B0}};

State& StateOf(uint32_t self) { return g_states[self]; }
int Points(const Guest& g, uint32_t self, uint32_t sp, uint32_t mp) {
  return g.i32(self + (IsMultiplayer(g, self) ? mp : sp));
}

void SpawnBalls(const Guest& g, uint32_t self, State& s, const Pending& e) {
  const int count = g.i32(self + kBallsToCreate);
  if (count <= 0) return;
  const float x = e.peg_x, y = e.peg_y - g.f32(self + kOffset);
  const float force = g.f32(self + kForce);
  const float step =
      count > 1 ? (g.f32(self + kMaxAngle) - g.f32(self + kMinAngle)) / float(count - 1) : 0.0f;
  float angle = g.f32(self + kMinAngle) - 1.570795f;
  const uint32_t sim = Simulation(g, self);
  const uint64_t pos = g.Pack(x, y);
  {
    Frame frame(g, 16);
    const uint32_t holder = frame.Alloc(8);
    for (int i = 0; i < count && i < 64; ++i, angle += step) {
      const uint32_t ball = g.Call(__imp__sub_82152068);
      if (!ball) break;
      g.Call(__imp__sub_8223B138, {sim, ball, 0});
      g.set32(holder, ball);
      g.Call(__imp__sub_821A5E40, {sim + sim::kBalls, holder});
      g.setf(ball + 20, x);
      g.setf(ball + 24, y);
      const uint32_t body = g.u32(ball + 44);
      if (body) g.Virtual(body, 4, {pos});
      g.Call(__imp__sub_8219B390, {ball});
      g.setf(ball + 200, x);
      g.setf(ball + 204, y);
      if (body) {
        g.Floats(double(force * std::cos(angle)), double(force * std::sin(angle)));
        g.Virtual(body, 32);
      }
    }
  }
  if (s.fever_seen) {
    AwardStyleShot(g, self, kFeverStyleName, Points(g, self, kFeverPointsSP, kFeverPointsMP),
                   e.peg_x, e.peg_y);
  }
  s.lightnings.push_back({e.peg_x, e.peg_y, g.f32(self + kLightningDuration), 0});
  const Geometry board = BoardGeometry(g, sim);
  SpawnEffect(g, sim, EffectOf(g, g_power_effect.Reference(g)),
              board.origin_x + e.peg_x * board.scale, board.origin_y + e.peg_y * board.scale,
              1.0f);
}

void PostStop(const Guest& g, uint32_t self, State& s) {
  PostSound(g, self, g_sound_stop);
  s.sound_on = false;
}

void QueueSpawn(const Guest& g, uint32_t self, State& s, uint32_t target, uint32_t ball) {
  if (std::any_of(s.pending.begin(), s.pending.end(),
                  [target](const Pending& e) { return e.target == target; })) {
    return;
  }
  Pending e{g.i32(self + kSpawnDelay),
            g.i32(self + kRemoveDelay),
            g.f32(target + 20),
            g.f32(target + 24),
            0.0f,
            0.0f,
            target};
  if (ball) {
    e.ball_x = g.f32(ball + 20);
    e.ball_y = g.f32(ball + 24);
  }
  s.pending.push_back(e);
  s.slow_latched = false;
  s.slow_hold = g.f32(self + kSlowdownDuration);
}

int ReadPegs(const Guest& g, uint32_t sim, Peg* pegs, bool& any_power) {
  const uint32_t begin = g.u32(sim + sim::kTargets), end = g.u32(sim + sim::kTargets + 4);
  any_power = false;
  if (!Guest::Plausible(begin) || end < begin) return 0;
  int count = 0;
  for (uint32_t a = begin; a < end && count < kMaxPegs; a += 4) {
    const uint32_t t = g.u32(a);
    const bool p = g.i32(t + target::kType) == 3 && g.i32(t + target::kState) == 1;
    any_power |= p;
    pegs[count++] = {g.f32(t + 20), g.f32(t + 24), t, p};
  }
  return count;
}

bool WillHitPowerPeg(const Guest& g, uint32_t self, const State& s, uint32_t ball, const Peg* pegs,
                     int count) {
  const uint32_t body = g.u32(ball + 44);
  if (!body || s.step <= 0.0f) return false;
  float x = g.f32(ball + 20), y = g.f32(ball + 24);
  float vx = g.f32(body + 8), vy = g.f32(body + 12);
  const int steps = std::clamp(g.i32(self + kSlowdownLookAhead), 0, 64);
  if (!MotionEnabled()) {
    constexpr float kReach = 3.5f;
    for (int i = 0; i < steps; ++i) {
      vy += s.gravity;
      const float dx = vx * s.step, dy = vy * s.step;
      const float len2 = dx * dx + dy * dy;
      for (int k = 0; k < count; ++k) {
        if (!pegs[k].power) continue;
        const float px = pegs[k].x - x, py = pegs[k].y - y;
        const float along = len2 > 0.0f ? std::clamp((px * dx + py * dy) / len2, 0.0f, 1.0f) : 0.0f;
        const float cx = px - dx * along, cy = py - dy * along;
        if (cx * cx + cy * cy <= kReach * kReach && i > 0) return true;
      }
      x += dx;
      y += dy;
    }
    return false;
  }
  uint32_t last = 0;
  for (int i = 0; i < steps; ++i) {
    vy += s.gravity;
    float left = 1.0f;
    for (int contact = 0; contact < 2 && left > 0.0f; ++contact) {
      const float dx = vx * s.step * left, dy = vy * s.step * left;
      const float a = dx * dx + dy * dy;
      if (a <= 0.0f) break;
      float first = 2.0f;
      int which = -1;
      for (int k = 0; k < count; ++k) {
        const float fx = x - pegs[k].x, fy = y - pegs[k].y;
        const float b = fx * dx + fy * dy;
        if (b >= 0.0f) continue;
        const float c = fx * fx + fy * fy - kContact * kContact;
        float t = 0.0f;
        if (c > 0.0f) {
          const float d = b * b - a * c;
          if (d < 0.0f) continue;
          t = (-b - std::sqrt(d)) / a;
          if (t > 1.0f) continue;
        }
        if (t < first) {
          first = t;
          which = k;
        }
      }
      if (which < 0) {
        x += dx;
        y += dy;
        break;
      }
      const Peg& p = pegs[which];
      x += dx * first;
      y += dy * first;
      if (p.power && i > 0 && p.address != last) return true;
      last = p.address;
      float nx = x - p.x, ny = y - p.y;
      const float len = std::hypot(nx, ny);
      if (len > 0.0f) {
        nx /= len;
        ny /= len;
      }
      const float into = vx * nx + vy * ny;
      if (into < 0.0f) {
        vx -= (1.0f + kBounce) * into * nx;
        vy -= (1.0f + kBounce) * into * ny;
      }
      left *= 1.0f - first;
    }
    if (s.width > 0.0f &&
        ((x < kBallRadius && vx < 0.0f) || (x > s.width - kBallRadius && vx > 0.0f))) {
      vx = -vx * kBounce;
    }
  }
  return false;
}

REX_FUNC(JimmyDestroy) {
  {
    std::lock_guard<std::recursive_mutex> lock(g_mutex);
    g_states.erase(ctx.r3.u32);
  }
  __imp__sub_821B3538(ctx, base);
}
REX_FUNC(JimmyGreenHit) {
  const Guest g{ctx, base};
  const uint32_t self = ctx.r3.u32, target = ctx.r4.u32, ball = ctx.r5.u32;
  __imp__sub_822B7B68(ctx, base);
  if (!target || g.i32(target + target::kState) != 2) return;
  std::lock_guard<std::recursive_mutex> lock(g_mutex);
  QueueSpawn(g, self, StateOf(self), target, ball);
}
REX_FUNC(JimmyTargetHit) {
  const Guest g{ctx, base};
  const uint32_t self = ctx.r3.u32, target = ctx.r4.u32, by = ctx.r5.u32;
  if (!target) return;
  bool green = false;
  {
    std::lock_guard<std::recursive_mutex> lock(g_mutex);
    green = StateOf(self).fever && g.i32(target + target::kType) == 3;
  }
  if (!green) return;
  ctx.r3.u64 = self;
  ctx.r4.u64 = target;
  ctx.r5.u64 = by;
  JimmyGreenHit(ctx, base);
}
REX_FUNC(JimmyUpdate) {
  const Guest g{ctx, base};
  const uint32_t self = ctx.r3.u32;
  std::lock_guard<std::recursive_mutex> lock(g_mutex);
  State& s = StateOf(self);
  if (s.slow_hold >= 0.0f) s.slow_hold -= kTick;
  if (s.miss_timer >= 0.0f && s.miss_timer < 99999.0f) s.miss_timer -= kTick;
  for (Lightning& l : s.lightnings) {
    l.life -= kTick;
    ++l.frame;
  }
  std::erase_if(s.lightnings, [](const Lightning& l) { return l.life <= 0.0f; });
  s.spot_angle += kTick * float(s.spot_direction);
  if (s.spot_angle >= 1.5707964f || !(s.spot_angle > 0.0f)) s.spot_direction = -s.spot_direction;

  const bool fever = InFever(g, self);
  if (fever && !s.fever) {
    s.fever_seen = true;
    if (g.i32(self + power::kState) == 3) {
      const uint32_t ball = g.u32(self + power::kBall);
      AwardStyleShot(g, self, kFeverStyleName, Points(g, self, kFeverPointsSP, kFeverPointsMP),
                     ball ? g.f32(ball + 20) : 0.0f, ball ? g.f32(ball + 24) : 0.0f);
    }
  }
  s.fever = fever;

  const uint32_t sim = Simulation(g, self);
  const std::vector<uint32_t> balls = Pointers(g, sim + sim::kBalls);
  const uint32_t first = balls.empty() ? 0 : balls[0];
  const uint32_t body = first ? g.u32(first + 44) : 0;
  if (body) {
    const float x = g.f32(first + 20), y = g.f32(first + 24);
    const float vx = g.f32(body + 8), vy = g.f32(body + 12);
    if (first == s.tracked_ball && !s.slow_latched && s.slow_hold <= 0.0f) {
      const float speed2 = s.last_vx * s.last_vx + s.last_vy * s.last_vy;
      const float moved = (x - s.last_x) * s.last_vx + (y - s.last_y) * s.last_vy;
      const float dvx = vx - s.last_vx, dvy = vy - s.last_vy;
      if (speed2 > 1e-6f && std::fabs(dvx) < 1e-5f && dvy > 0.0f && dvy < 0.05f && moved > 0.0f) {
        s.step = moved / speed2;
        s.gravity = dvy;
      }
    }
    s.tracked_ball = first;
    s.last_x = x;
    s.last_y = y;
    s.last_vx = vx;
    s.last_vy = vy;
  } else {
    s.tracked_ball = 0;
  }

  if (s.pending.empty() && s.removals.empty() && !s.sound_on) return;
  const std::vector<uint32_t> targets = Pointers(g, sim + sim::kTargets);
  const auto alive = [&targets](uint32_t t) {
    return std::find(targets.begin(), targets.end(), t) != targets.end();
  };
  for (size_t i = 0; i < s.pending.size();) {
    Pending& e = s.pending[i];
    if (e.spawn_delay-- <= 1) {
      const Pending done = e;
      s.pending.erase(s.pending.begin() + i);
      SpawnBalls(g, self, s, done);
      if (alive(done.target)) {
        g.Virtual(done.target, 36, {g.Pack(done.peg_x, done.peg_y)});
        s.removals.push_back({done.target, done.remove_delay});
      }
      continue;
    }
    if (alive(e.target)) {
      const float range = g.f32(self + kShakeRange);
      const float dx = float(std::rand()) / float(RAND_MAX) * range - range * 0.5f;
      const float dy = float(std::rand()) / float(RAND_MAX) * range - range * 0.5f;
      g.Virtual(e.target, 36, {g.Pack(e.peg_x + dx, e.peg_y + dy)});
    }
    ++i;
  }
  for (size_t i = 0; i < s.removals.size();) {
    if (s.removals[i].delay-- <= 0) {
      if (alive(s.removals[i].target)) g.set8(s.removals[i].target + 53, 1);
      s.removals.erase(s.removals.begin() + i);
      continue;
    }
    ++i;
  }
  if (s.slow_latched && s.sound_on && s.miss_timer < 0.0f && balls.size() == 1) {
    PostStop(g, self, s);
    s.slow_latched = false;
    s.miss_timer = 99999.0f;
  }
  if (s.sound_on && balls.empty()) PostStop(g, self, s);
}
REX_FUNC(JimmyTimeScale) {
  const Guest g{ctx, base};
  const uint32_t self = ctx.r3.u32;
  std::lock_guard<std::recursive_mutex> lock(g_mutex);
  State& s = StateOf(self);
  const uint32_t sim = Simulation(g, self);
  double scale = 1.0;
  if (g.f32(sim + 176) >= 1.0f) {
    static Peg pegs[kMaxPegs];
    bool any_power = false, hit = false;
    const int count = ReadPegs(g, sim, pegs, any_power);
    if (any_power) {
      const uint32_t begin = g.u32(sim + sim::kBalls), end = g.u32(sim + sim::kBalls + 4);
      for (uint32_t a = begin; Guest::Plausible(begin) && a < end && end - begin <= 0x1000u;
           a += 4) {
        if (WillHitPowerPeg(g, self, s, g.u32(a), pegs, count)) {
          hit = true;
          break;
        }
      }
    }
    if (hit) {
      s.miss_timer = 0.5f;
      if (!s.sound_on) {
        PostSound(g, self, g_sound_slow);
        s.sound_on = true;
      }
      s.slow_latched = true;
    }
    if (hit || s.slow_hold > 0.0f || s.slow_latched) scale = double(g.f32(self + kSlowdown));
  }
  ctx.f1.f64 = scale;
}
REX_FUNC(JimmyBallFired) {
  const uint32_t self = ctx.r3.u32;
  __imp__sub_822B7D28(ctx, base);
  std::lock_guard<std::recursive_mutex> lock(g_mutex);
  State& s = StateOf(self);
  s.bucket_count = 0;
  s.slow_latched = false;
  s.miss_timer = 99999.0f;
  if (MotionEnabled()) {
    const Guest g{ctx, base};
    const Geometry board = BoardGeometry(g, Simulation(g, self));
    s.width = board.scale > 0.0f ? float(board.w) / board.scale : 0.0f;
  }
}
REX_FUNC(JimmyBallCaught) {
  const Guest g{ctx, base};
  const uint32_t self = ctx.r3.u32, ball = ctx.r4.u32;
  std::lock_guard<std::recursive_mutex> lock(g_mutex);
  State& s = StateOf(self);
  ++s.bucket_count;
  if (s.bucket_count >= g.i32(self + kFrenzyNum)) {
    AwardStyleShot(g, self, kFrenzyStyleName,
                   (s.bucket_count - 1) * Points(g, self, kFrenzyPointsSP, kFrenzyPointsMP),
                   ball ? g.f32(ball + 20) : 0.0f, ball ? g.f32(ball + 24) : 0.0f);
  }
}
REX_FUNC(JimmyReset) {
  const Guest g{ctx, base};
  const uint32_t self = ctx.r3.u32;
  g.set32(self + power::kBall, 0);
  std::lock_guard<std::recursive_mutex> lock(g_mutex);
  State& s = StateOf(self);
  s.bucket_count = 0;
  if (s.slow_latched && s.sound_on) PostStop(g, self, s);
  s.slow_latched = false;
}
REX_FUNC(JimmySwitchedOff) {
  const uint32_t self = ctx.r3.u32;
  __imp__sub_822B8458(ctx, base);
  std::lock_guard<std::recursive_mutex> lock(g_mutex);
  State& s = StateOf(self);
  s.slow_latched = false;
  s.slow_hold = -1.0f;
  s.miss_timer = 99999.0f;
}
REX_FUNC(JimmyDrawDim) {
  const Guest g{ctx, base};
  const uint32_t self = ctx.r3.u32 - kRendererAt, graphics = ctx.r4.u32;
  if (g.i32(self + power::kState) != 3) return;
  const uint32_t sim = Simulation(g, self);
  if (g.u32(sim + sim::kBalls) == g.u32(sim + sim::kBalls + 4)) return;
  const Geometry board = BoardGeometry(g, sim);
  const uint32_t white = OverlaysEnabled() ? ImageOf(g, kBallImage) : 0;
  if (!white || board.w <= 0 || board.h <= 0) {
    SetColor(g, graphics, 0, 0, 0, kDimAlpha);
    FillRect(g, graphics, 0, 0, board.w, board.h);
    return;
  }
  Overlay o;
  o.image = white;
  o.one_texel = true;
  o.w = board.w;
  o.h = board.h;
  o.r = o.green = o.b = 0;
  o.alpha = float(kDimAlpha) / 255.0f;
  const uint32_t begin = g.u32(sim + sim::kBalls), end = g.u32(sim + sim::kBalls + 4);
  for (uint32_t a = begin; Guest::Plausible(begin) && a < end && o.points < 8; a += 4) {
    const uint32_t ball = g.u32(a);
    o.point[o.points][0] = g.f32(ball + 20) * board.scale / float(board.w);
    o.point[o.points][1] = g.f32(ball + 24) * board.scale / float(board.h);
    ++o.points;
  }
  float angle = 0.0f;
  {
    std::lock_guard<std::recursive_mutex> lock(g_mutex);
    angle = StateOf(self).spot_angle;
  }
  o.spots = true;
  o.anchor[0][0] = 0.3f;
  o.anchor[0][1] = 1.2f;
  o.anchor[1][0] = 0.7f;
  o.anchor[1][1] = 1.2f;
  o.aim[0][0] = std::cos(angle);
  o.aim[0][1] = 0.0f;
  o.aim[1][0] = std::sin(angle);
  o.aim[1][1] = 0.0f;
  DrawOverlay(g, graphics, o);
}
REX_FUNC(JimmyDrawLightning) {
  const Guest g{ctx, base};
  const uint32_t self = ctx.r3.u32 - kRendererAt, graphics = ctx.r4.u32;
  std::lock_guard<std::recursive_mutex> lock(g_mutex);
  const State& s = StateOf(self);
  if (s.lightnings.empty()) return;
  const Geometry board = BoardGeometry(g, Simulation(g, self));
  const uint32_t mode = g.u32(graphics + kGraphicsMode);
  const uint8_t colorize = g.u8(graphics + kGraphicsColorize);
  for (const Lightning& l : s.lightnings) {
    const uint32_t img = ImageOf(g, g_lightning[(l.frame / 3) % 4].Reference(g));
    if (!img) continue;
    const float half = float(g.i32(img + 64)) * 0.15f;
    const float x = board.origin_x + l.x * board.scale;
    const float top = board.origin_y, bot = board.origin_y + l.y * board.scale;
    const float corners[4][2] = {{x - half, top}, {x + half, top}, {x + half, bot}, {x - half, bot}};
    g.set8(graphics + kGraphicsColorize, 1);
    g.set32(graphics + kGraphicsMode, 1);
    if (l.frame <= 19) {
      SetColor(g, graphics, 200, 200, 255, 255);
    } else {
      SetColor(g, graphics, 128, 128, 255, 255);
    }
    DrawQuad(g, graphics, img, corners);
  }
  g.set32(graphics + kGraphicsMode, mode);
  g.set8(graphics + kGraphicsColorize, colorize);
}

void Register(const Guest& g) {
  if (g_vtable) return;
  g_vtable = CopyVtable(g, kGameVtable, power::kSlots);
  g_renderer_vtable = CopyVtable(g, kGameRendererVtable, power::kRendererSlots);
  if (!g_vtable || !g_renderer_vtable) return;
  const auto slot = [&g](uint32_t idx, PPCFunc* fn) { g.set32(g_vtable + idx * 4, Thunk(fn)); };
  slot(2, JimmyDestroy);
  slot(11, JimmyTargetHit);
  slot(18, JimmyTimeScale);
  slot(19, JimmyUpdate);
  slot(27, JimmyBallFired);
  slot(29, JimmyReset);
  slot(31, JimmyGreenHit);
  slot(35, JimmyBallCaught);
  slot(43, JimmySwitchedOff);
  const auto draw = [&g](uint32_t idx, PPCFunc* fn) {
    g.set32(g_renderer_vtable + idx * 4, Thunk(fn));
  };
  draw(13, JimmyDrawLightning);
  draw(14, JimmyDrawDim);
  g_sound_slow = PermanentChars(g, "Play_Jimmy_Power_SlowDown_Start");
  g_sound_stop = PermanentChars(g, "Play_Jimmy_Power_Stop");
}

}  // namespace jimmy

// ============================================================================
// Master Select (2 rows + 6 costumes) & Multiplayer Lobby (7 masters + random)
// ============================================================================
namespace ui_ext {

constexpr uint32_t kStatics = 0x416C8000u << 1;
constexpr uint32_t kMainRowCount = kStatics + 10132;
constexpr uint32_t kMainRowGuard = kStatics + 10136;
constexpr uint32_t kSceneLayout = 160;
constexpr uint32_t kSceneButtons = 388;
constexpr uint32_t kLayoutAltRowOrigin = 36;
constexpr uint32_t kLayoutAltRowStep = 44;
constexpr uint32_t kFirstRow = 5;
constexpr int32_t kPs4AltRowOrigin[2] = {565, 1163};
constexpr int32_t kPs4AltRowStep[2] = {465, 0};

struct RegGuard {
  PPCContext& ctx;
  PPCRegister saved[8];
  uint64_t lr;
  explicit RegGuard(PPCContext& c)
      : ctx(c),
        saved{c.r3, c.r4, c.r5, c.r6, c.r7, c.r8, c.r9, c.r10},
        lr(c.lr) {}
  ~RegGuard() {
    PPCRegister* const dst[] = {&ctx.r3, &ctx.r4, &ctx.r5, &ctx.r6,
                                &ctx.r7, &ctx.r8, &ctx.r9, &ctx.r10};
    for (int i = 0; i < 8; ++i) *dst[i] = saved[i];
    ctx.lr = lr;
  }
};

// Costume state machine helper for POPANIM_<group>_MASTER_SELECT_COSTUMES (6 costumes -> 30 states).
bool SixCostumesReady(const Guest& g) {
  if (!g_mod_configured.load(std::memory_order_acquire) || !REXCVAR_GET(peggle2_dlc_master_select)) {
    return false;
  }
  const int cached = g_six_costumes_detected.load(std::memory_order_acquire);
  if (cached >= 0) return cached == 1;
  // Preserve incoming PPC argument/link registers across guest resource probing so callers can fall back cleanly.
  RegGuard reg_guard(g.ctx);
  const bool six = HasResource(g, __imp__sub_82168D48, "POPANIM_MASTERS_WENDY_MASTER_SELECT_COSTUMES");
  if (six) {
    g_ps4_content_detected.store(true, std::memory_order_release);
    g_six_costumes_detected.store(1, std::memory_order_release);
    REXLOG_INFO("[mm] Master Select: 6-costume PS4 PopAnims active");
    return true;
  }
  // Only cache negative once resource manager is populated.
  if (HasResource(g, __imp__sub_82168D48, "POPANIM_MASTERS_BJORN_MASTER_SELECT_COSTUMES")) {
    g_six_costumes_detected.store(0, std::memory_order_release);
  }
  return false;
}

uint32_t CostumeStateId(uint32_t costume_zero_based, bool locked) {
  if (costume_zero_based >= 4) {
    if (locked) return 5;  // Costume 1's silhouette state for locked masters
    return (costume_zero_based == 4) ? 26 : 29;
  }
  return costume_zero_based * 6u + 2u + (locked ? 3u : 0u);
}

// Multiplayer lobby state
constexpr uint32_t kLayoutMaster1 = 20;
constexpr uint32_t kLayoutPip1 = 116;
constexpr uint32_t kLayoutOptions = 244;
constexpr uint32_t kButtonAnchor = 468;
constexpr uint32_t kButtonPlayer = 480;
constexpr uint32_t kPlayerAnim = 104;
constexpr uint32_t kAnimPopAnim = 152;
constexpr uint32_t kPopAnimScale = 224;
constexpr int32_t kPs4Masters[8][2] = {{910, 200},  {1194, 160}, {1470, 120}, {1748, 80},
                                       {2028, 80},  {2301, 120}, {2580, 160}, {2860, 200}};
constexpr int32_t kPs4Pips[4][2] = {{-380, -100}, {-125, -100}, {-380, 150}, {-125, 150}};
constexpr int32_t kPs4Options[2] = {556, 14};
constexpr float kPs4MasterScale = 0.8f;

uint32_t g_lobby_buttons = kLobbyMasters;
uint32_t g_lobby_layout = 0;
uint32_t g_lobby_extra = 0;
thread_local uint32_t t_lobby_init_self = 0;

uint32_t CountLobbyButtons(const Guest& g) {
  const uint32_t begin = g.u32(kMastersBegin), end = g.u32(kMastersEnd);
  const uint32_t count = (Guest::Plausible(begin) && end > begin) ? (end - begin) >> 8 : 0;
  uint32_t buttons = kLobbyMasters;
  while (buttons < count && buttons < kMostMasters) {
    std::string group = g.String(begin + 256u * buttons + 128u);
    for (char& c : group) c = char(std::toupper(static_cast<unsigned char>(c)));
    const std::string id = "POPANIM_" + group + "_MULTIPLAYER_LOBBY_BUTTON";
    if (group.empty() || !HasResource(g, __imp__sub_82168D48, id)) {
      break;
    }
    ++buttons;
  }
  return buttons;
}

uint32_t PlaceholderForButton(uint32_t button) {
  if (!Guest::Plausible(g_lobby_layout)) return 0;
  if (button < kLobbyMasters) return g_lobby_layout + kLayoutMaster1 + 16u * button;
  if (button < g_lobby_buttons) {
    return Guest::Plausible(g_lobby_extra) ? g_lobby_extra + 16u * (button - kLobbyMasters) : 0;
  }
  return g_lobby_layout + kLayoutMaster1 + 16u * kLobbyMasters;
}

bool IsRowPlaceholder(uint32_t placeholder) {
  if (g_lobby_buttons <= kLobbyMasters || !g_lobby_layout || !g_lobby_extra) return false;
  for (uint32_t b = 0; b <= g_lobby_buttons; ++b) {
    if (PlaceholderForButton(b) == placeholder) return true;
  }
  return false;
}

void LobbyRowPosition(uint32_t button, int32_t& x, int32_t& y) {
  const double slot = double(button) + double(kMostMasters - g_lobby_buttons) * 0.5;
  const uint32_t a = uint32_t(slot), b = (a + 1u < 8u) ? a + 1u : a;
  const double t = slot - double(a);
  const auto mix = [t](int32_t p, int32_t q) {
    const double v = double(p) + double(q - p) * t;
    return int32_t(v < 0.0 ? v - 0.5 : v + 0.5);
  };
  x = mix(kPs4Masters[a][0], kPs4Masters[b][0]);
  y = mix(kPs4Masters[a][1], kPs4Masters[b][1]);
}

void ScaleLobbyButton(const Guest& g, uint32_t button) {
  if (!Guest::Plausible(button)) return;
  const uint32_t anim = g.u32(button + kButtonPlayer + kPlayerAnim);
  if (!Guest::Plausible(anim)) return;
  const uint32_t popanim = g.u32(anim + kAnimPopAnim);
  if (!Guest::Plausible(popanim)) return;
  g.setf(popanim + kPopAnimScale, kPs4MasterScale * ArtScale(g));
}

}  // namespace ui_ext

}  // namespace

void SetModConfigured(bool enabled) {
  g_mod_configured.store(enabled, std::memory_order_release);
}
bool IsModConfigured() { return g_mod_configured.load(std::memory_order_acquire); }
bool IsModActive() {
  return g_mod_configured.load(std::memory_order_acquire) &&
         g_ps4_content_detected.load(std::memory_order_acquire);
}
int SelectedMasterSlot() { return g_master_slot.load(std::memory_order_relaxed); }
void RequestMasterSlot(int slot) { g_requested_slot.store(slot, std::memory_order_relaxed); }
uint32_t MasterSlotCount() { return g_master_slots.load(std::memory_order_relaxed); }

bool HasSixCostumes() { return g_six_costumes_detected.load(std::memory_order_acquire) == 1; }
uint32_t GetMasterCount() {
  auto* rt = rex::Runtime::instance();
  if (!rt || !rt->virtual_membase()) return 5;
  const uint8_t* base = rt->virtual_membase();
  uint32_t beg = 0, end = 0;
  std::memcpy(&beg, base + kMastersBegin, 4);
  std::memcpy(&end, base + kMastersEnd, 4);
  beg = std::byteswap(beg);
  end = std::byteswap(end);
  if (!Guest::Plausible(beg) || end <= beg) return 5;
  return (end - beg) >> 8;
}
uint32_t GetLobbyButtonCount() { return ui_ext::g_lobby_buttons; }
bool IsPurplePegsVtable(uint32_t vtable_ea) {
  const uint32_t v = g_windy_vtable_ea.load(std::memory_order_acquire);
  return v != 0 && vtable_ea == v;
}
uint64_t GetTextureWriteCount() { return g_texture_writes.load(std::memory_order_relaxed); }

}  // namespace peggle2::mm

using peggle2::mm::Guest;

// ============================================================================
// Weak-Symbol Guest Hooks (zero edits to peggle2/generated/default/*.cpp)
// ============================================================================

// 1. Static class initializer: register PurplePegs & Extended MultiBall vtables.
REX_HOOK_RAW(sub_82874588) {
  __imp__sub_82874588(ctx, base);
  if (!peggle2::mm::PowersEnabled()) return;
  const uint64_t r3 = ctx.r3.u64;
  const Guest g{ctx, base};
  peggle2::mm::jimmy::Register(g);
  peggle2::mm::windy::Register(g);
  ctx.r3.u64 = r3;
  REXLOG_INFO("[mm] Registered PS4 power classes (PurplePegs + Extended MultiBall)");
}

// 2. MultiBall::GetRtClass: register with expanded PS4 object size (248 B).
REX_HOOK_RAW(sub_821B23D8) {
  if (!peggle2::mm::PowersEnabled()) {
    __imp__sub_821B23D8(ctx, base);
    return;
  }
  const Guest g{ctx, base};
  uint32_t cls = g.u32(peggle2::mm::jimmy::kClassVariable);
  if (!cls) {
    cls = peggle2::mm::NewClass(g);
    g.set32(peggle2::mm::jimmy::kClassVariable, cls);
    if (cls) {
      peggle2::mm::FinishClass(g, cls, "MultiBall", peggle2::mm::jimmy::kFactory,
                               peggle2::mm::jimmy::kSymbols, peggle2::mm::jimmy::kObjectSize);
    }
  }
  ctx.r3.u64 = cls;
}

// 3. MultiBall::Factory: construct expanded object + apply PS4 vtable & field defaults.
REX_HOOK_RAW(sub_821B4148) {
  if (!peggle2::mm::PowersEnabled() || !peggle2::mm::jimmy::g_vtable) {
    __imp__sub_821B4148(ctx, base);
    return;
  }
  using namespace peggle2::mm::jimmy;
  const Guest g{ctx, base};
  const uint32_t self = g.Call(__imp__sub_82369B48, {kObjectSize});
  if (self) {
    std::memset(base + self, 0, kObjectSize);
    g.Call(__imp__sub_821B3488, {self});
    g.set32(self, g_vtable);
    g.set32(self + kRendererAt, g_renderer_vtable);
    g.set32(self + kRemoveDelay, 1);
    g.setf(self + kSlowdownDuration, 0.0f);
    g.setf(self + kSlowdown, 0.1f);
    g.set32(self + kSlowdownLookAhead, 6);
    g.setf(self + kLightningDuration, 0.75f);
    g.set32(self + kFrenzyPointsSP, 10000);
    g.set32(self + kFrenzyPointsMP, 5000);
    g.set32(self + kFrenzyNum, 2);
    g.set32(self + kFeverPointsSP, 25000);
    g.set32(self + kFeverPointsMP, 10000);
  }
  ctx.r3.u64 = self;
}

// 4. MultiBall::DeclareSymbols: declare base 360 properties, then append PS4 fields.
REX_HOOK_RAW(sub_821B24B0) {
  const uint32_t builder = ctx.r3.u32, type = ctx.r4.u32;
  __imp__sub_821B24B0(ctx, base);
  if (!peggle2::mm::PowersEnabled()) return;
  const Guest g{ctx, base};
  peggle2::mm::DeclareProperties(g, builder, type, 0, false, peggle2::mm::jimmy::kProperties);
}

// Redirect only the mouse-generated navigation event. The 360 controller
// normally routes Down to Random and ignores horizontal moves on row two.
REX_HOOK_RAW(sub_82261DB8) {
  const Guest g{ctx, base};
  const int requested = peggle2::mm::g_requested_slot.exchange(-1);
  if (requested >= 0 && Guest::Plausible(ctx.r3.u32)) {
    const uint32_t scene = g.u32(ctx.r3.u32 + 132);
    if (Guest::Plausible(scene)) {
      const uint32_t count = g.u32(scene + peggle2::mm::ui_ext::kSceneButtons);
      if (count == 8 && requested < 8) ctx.r4.u64 = uint32_t(requested);
    }
  }
  __imp__sub_82261DB8(ctx, base);
}

// Read the selected button from the model. The argument may already be
// the randomly chosen character, which is different from the Random card.
REX_HOOK_RAW(sub_82261E60) {
  const Guest g{ctx, base};
  if (Guest::Plausible(ctx.r3.u32)) {
    const uint32_t model = g.u32(ctx.r3.u32 + 24);
    if (Guest::Plausible(model)) {
      const auto slot = g.u32(model + 64);
      peggle2::mm::g_master_slot.store(slot < 8 ? int(slot) : -1);
    }
  }
  __imp__sub_82261E60(ctx, base);
}

// 5. SingleplayerMasterSelectScene::PlaceButtons: place row 2 when >6 buttons.
REX_HOOK_RAW(sub_821F8AB0) {
  const bool active =
      peggle2::mm::IsModConfigured() && REXCVAR_GET(peggle2_dlc_master_select);
  const uint32_t self = ctx.r3.u32;
  if (active && Guest::Plausible(self)) {
    const Guest g{ctx, base};
    const uint32_t buttons = g.u32(self + peggle2::mm::ui_ext::kSceneButtons);
    if (buttons > peggle2::mm::ui_ext::kFirstRow + 1 && buttons <= 16) {
      peggle2::mm::g_ps4_content_detected.store(true, std::memory_order_release);
      g.set32(peggle2::mm::ui_ext::kMainRowCount, peggle2::mm::ui_ext::kFirstRow);
      g.set32(peggle2::mm::ui_ext::kMainRowGuard,
              g.u32(peggle2::mm::ui_ext::kMainRowGuard) | 1u);
      const uint64_t lr = ctx.lr;
      if (g.Call(__imp__sub_82163B08, {self + peggle2::mm::ui_ext::kSceneLayout}) & 0xFFu) {
        const uint32_t layout =
            g.Call(__imp__sub_821F96B0, {self + peggle2::mm::ui_ext::kSceneLayout});
        if (Guest::Plausible(layout)) {
          g.set32(layout + peggle2::mm::ui_ext::kLayoutAltRowOrigin,
                  uint32_t(peggle2::mm::ui_ext::kPs4AltRowOrigin[0]));
          g.set32(layout + peggle2::mm::ui_ext::kLayoutAltRowOrigin + 4,
                  uint32_t(peggle2::mm::ui_ext::kPs4AltRowOrigin[1]));
          g.set32(layout + peggle2::mm::ui_ext::kLayoutAltRowStep,
                  uint32_t(peggle2::mm::ui_ext::kPs4AltRowStep[0]));
          g.set32(layout + peggle2::mm::ui_ext::kLayoutAltRowStep + 4,
                  uint32_t(peggle2::mm::ui_ext::kPs4AltRowStep[1]));
        }
      }
      ctx.lr = lr;
      ctx.r3.u64 = self;
    }
  }
  __imp__sub_821F8AB0(ctx, base);
  if (Guest::Plausible(self)) {
    const Guest g{ctx, base};
    // Layout runs every frame, including between an input pulse and the
    // corresponding controller update. Only publish the layout here.
    peggle2::mm::g_master_slots.store(g.u32(self + peggle2::mm::ui_ext::kSceneButtons));
  }
}

// 6. Master Select costume animation state setup (6 costumes in 32-bit state machine).
REX_HOOK_RAW(sub_821F8390) {
  const Guest g{ctx, base};
  const uint32_t owner = ctx.r3.u32;
  const uint32_t button_idx = ctx.r4.u32;
  const uint32_t arg_anim_id = ctx.r5.u32;
  if (!peggle2::mm::ui_ext::SixCostumesReady(g)) {
    __imp__sub_821F8390(ctx, base);
    return;
  }
  const uint32_t popanim = g.Call(__imp__sub_821F8D78, {owner, button_idx});
  if (!popanim) return;

  const uint32_t machine = popanim + 480;
  const uint32_t state_map = machine + 16;

  auto add_state = [&](uint32_t id, std::string_view name,
                       uint32_t unk4, uint8_t f8, uint8_t f9) {
    if (id >= 32) return;
    // Each key and guest string is copied into the map before this call returns.
    peggle2::mm::Frame frame(g, 64);
    const uint32_t key_ptr = frame.Alloc(4);
    g.set32(key_ptr, id);
    const uint32_t node = g.Call(__imp__sub_8222B5D8, {state_map, key_ptr});
    if (!node) return;
    g.set32(node + 0, id);
    g.set32(node + 4, unk4);
    g.set8(node + 8, f8);
    g.set8(node + 9, f9);
    peggle2::mm::GuestString s(g, frame, name);
    g.Call(__imp__sub_82191080, {node + 12, s.address()});
  };

  {
    add_state(0, "stop", 0, 1, 0);
    uint32_t base_state = 2;
    for (uint32_t c = 1; c <= 6; ++c) {
      char buf[32];
      std::snprintf(buf, sizeof(buf), "%u_in", c);
      add_state(base_state - 1, buf, 1, 0, 1);
      std::snprintf(buf, sizeof(buf), "%u_idle", c);
      add_state(base_state, buf, 1, 1, 0);
      std::snprintf(buf, sizeof(buf), "%u_out", c);
      add_state(base_state + 1, buf, 1, 0, 1);
      g.Call(__imp__sub_8222A818, {machine, 0, base_state, base_state - 1});
      g.Call(__imp__sub_8222A818, {machine, base_state, 0, base_state + 1});

      if (c <= 4) {
        std::snprintf(buf, sizeof(buf), "%u_locked_in", c);
        add_state(base_state + 2, buf, 2, 0, 1);
        std::snprintf(buf, sizeof(buf), "%u_locked_idle", c);
        add_state(base_state + 3, buf, 2, 1, 0);
        std::snprintf(buf, sizeof(buf), "%u_locked_out", c);
        add_state(base_state + 4, buf, 2, 0, 1);
        g.Call(__imp__sub_8222A818, {machine, 0, base_state + 3, base_state + 2});
        g.Call(__imp__sub_8222A818, {machine, base_state + 3, 0, base_state + 4});
      }
      base_state += (c > 4) ? 3u : 6u;
    }
  }

  const uint32_t player = popanim + 528;
  g.Virtual(player, 4);
  g.set32(popanim + 556, machine);
  g.Call(__imp__sub_8222B2C8, {player, arg_anim_id});
  g.Call(__imp__sub_8222AA38, {player, 0, 1});
}

// 7. Master Select costume picture disable (costumes 5 & 6 mapped into 32 states).
REX_HOOK_RAW(sub_821F95A0) {
  const Guest g{ctx, base};
  const uint32_t owner = ctx.r3.u32;
  const uint32_t button_idx = ctx.r4.u32;
  const uint32_t costume = ctx.r5.u32;
  if (costume < 4 || !peggle2::mm::ui_ext::SixCostumesReady(g)) {
    __imp__sub_821F95A0(ctx, base);
    return;
  }
  const uint32_t popanim = g.Call(__imp__sub_821F8D78, {owner, button_idx});
  if (!popanim) return;
  const uint32_t player = popanim + 528;
  const uint32_t idle_state = peggle2::mm::ui_ext::CostumeStateId(costume, false);
  const uint32_t locked_state = peggle2::mm::ui_ext::CostumeStateId(costume, true);
  g.Call(__imp__sub_8222AA38, {player, locked_state, 0});
  g.Call(__imp__sub_8222AA38, {player, idle_state, 0});
  g.Call(__imp__sub_8222AD10, {player, 0});
}

// 8. Master Select costume picture enable (costumes 5 & 6 mapped into 32 states).
REX_HOOK_RAW(sub_821F9618) {
  const Guest g{ctx, base};
  const uint32_t self = ctx.r3.u32;
  const uint32_t button_idx = ctx.r4.u32;
  const uint32_t costume = Guest::Plausible(self) ? g.u32(self + 632) : 0;
  if (costume < 4 || !peggle2::mm::ui_ext::SixCostumesReady(g)) {
    __imp__sub_821F9618(ctx, base);
    return;
  }
  const uint32_t popanim = g.Call(__imp__sub_821F8D78, {self, button_idx});
  if (!popanim) return;
  const uint32_t player = popanim + 528;
  const bool locked = (g.Call(__imp__sub_821F9498, {self}) & 0xFFu) != 0;
  if (locked) {
    g.Call(__imp__sub_8222AA38, {player, peggle2::mm::ui_ext::CostumeStateId(costume, true), 1});
  }
  g.Call(__imp__sub_8222AA38, {player, peggle2::mm::ui_ext::CostumeStateId(costume, false), 1});
  constexpr uint32_t kAnimChildStr = uint32_t(int32_t(-2104492032) - 27860);
  constexpr uint32_t kIdleTriggerStr = uint32_t(int32_t(-2113011712) - 28352);
  const uint32_t child = g.Call(__imp__sub_8225D5D0, {g.u32(self + 152), kAnimChildStr});
  if (Guest::Plausible(child)) {
    g.Virtual(child, 8, {kIdleTriggerStr});
  }
}

// 9 & 9b. MultiplayerLobbyLayout button init + injection before PostButtonInit.
REX_HOOK_RAW(sub_82206AC0) {
  const bool active = peggle2::mm::IsModConfigured() && REXCVAR_GET(peggle2_dlc_mp_masters);
  const uint32_t self = ctx.r3.u32;
  uint32_t prev_init = 0;
  if (active && Guest::Plausible(self)) {
    peggle2::mm::ui_ext::RegGuard reg_guard(ctx);
    const Guest g{ctx, base};
    uint32_t buttons = peggle2::mm::ui_ext::CountLobbyButtons(g);
    if (buttons > peggle2::mm::kLobbyMasters && !peggle2::mm::ui_ext::g_lobby_extra) {
      const uint32_t made = g.Call(__imp__sub_82369B48, {32});
      if (Guest::Plausible(made)) {
        std::memset(base + made, 0, 32);
        peggle2::mm::ui_ext::g_lobby_extra = made;
      } else {
        buttons = peggle2::mm::kLobbyMasters;
      }
    }
    peggle2::mm::ui_ext::g_lobby_buttons = buttons;
    if (buttons > peggle2::mm::kLobbyMasters) {
      peggle2::mm::g_ps4_content_detected.store(true, std::memory_order_release);
      prev_init = peggle2::mm::ui_ext::t_lobby_init_self;
      peggle2::mm::ui_ext::t_lobby_init_self = self;
    }
  }
  __imp__sub_82206AC0(ctx, base);
  if (active) peggle2::mm::ui_ext::t_lobby_init_self = prev_init;
}

REX_HOOK_RAW(sub_82207C30) {
  const uint32_t self = ctx.r3.u32;
  if (peggle2::mm::ui_ext::t_lobby_init_self == self &&
      peggle2::mm::ui_ext::g_lobby_buttons > peggle2::mm::kLobbyMasters) {
    peggle2::mm::ui_ext::t_lobby_init_self = 0;
    peggle2::mm::ui_ext::RegGuard reg_guard(ctx);
    const Guest g{ctx, base};

    constexpr uint32_t kPanelNameAddr = uint32_t(int32_t(-2104492032) - 27896);
    const uint32_t panel = g.Call(__imp__sub_8225D5D0, {g.u32(self + 4), kPanelNameAddr});
    const uint32_t masters_base = g.u32(peggle2::mm::kMastersBegin);
    const uint32_t map_obj = self + 532;
    peggle2::mm::Frame frame(g, 128);
    const uint32_t idx_ptr = frame.Alloc(4);
    const uint32_t str_buf = frame.Alloc(32);

    for (uint32_t idx = peggle2::mm::kLobbyMasters; idx < peggle2::mm::ui_ext::g_lobby_buttons;
         ++idx) {
      g.set32(idx_ptr, idx);
      const uint32_t elem = g.Call(__imp__sub_82209048, {map_obj, idx_ptr});
      const uint32_t rec = masters_base + (idx << 8);
      g.Call(__imp__sub_8236DF20, {str_buf, rec + 128});
      g.Call(__imp__sub_82203FD8, {elem, str_buf});
      g.Call(__imp__sub_82382BB8, {str_buf});
      std::memset(base + str_buf, 0, 32);

      if (Guest::Plausible(elem)) {
        g.Virtual(elem, 72, {panel});
        if (g.i32(elem + 476) == 2) {
          g.set8(elem + 708, 0);
          g.Call(__imp__sub_8222AA38, {elem + 480, 8, 0});
          g.Call(__imp__sub_8222AA38, {elem + 480, 2, g.u8(elem + 708)});
        }
        g.Virtual(elem, 24, {1});
      }
    }
  }
  __imp__sub_82207C30(ctx, base);
}

// 10. MultiplayerLobbyLayout::PlaceButtons: apply PS4 row + place buttons 5..6.
REX_HOOK_RAW(sub_82207658) {
  const uint32_t self = ctx.r3.u32;
  const bool expand = peggle2::mm::IsModConfigured() && REXCVAR_GET(peggle2_dlc_mp_masters) &&
                      peggle2::mm::ui_ext::g_lobby_buttons > peggle2::mm::kLobbyMasters &&
                      peggle2::mm::ui_ext::g_lobby_extra != 0;
  bool layout_ready = false;
  if (expand && Guest::Plausible(self)) {
    peggle2::mm::ui_ext::RegGuard reg_guard(ctx);
    const Guest g{ctx, base};
    if (g.Call(__imp__sub_82163B08, {self + 32}) & 0xFFu) {
      const uint32_t mgr = g.Call(__imp__sub_82399DC0);
      const uint32_t layout = Guest::Plausible(mgr) ? g.Call(__imp__sub_8214F248, {mgr, self + 32}) : 0;
      if (Guest::Plausible(layout)) {
        peggle2::mm::ui_ext::g_lobby_layout = layout;
        layout_ready = true;
        for (uint32_t b = 0; b <= peggle2::mm::ui_ext::g_lobby_buttons; ++b) {
          int32_t x = 0, y = 0;
          peggle2::mm::ui_ext::LobbyRowPosition(b, x, y);
          const uint32_t ph = peggle2::mm::ui_ext::PlaceholderForButton(b);
          if (!Guest::Plausible(ph)) continue;
          g.set32(ph, uint32_t(x));
          g.set32(ph + 4, uint32_t(y));
        }
        for (uint32_t i = 0; i < 4; ++i) {
          g.set32(layout + peggle2::mm::ui_ext::kLayoutPip1 + 16u * i,
                  uint32_t(peggle2::mm::ui_ext::kPs4Pips[i][0]));
          g.set32(layout + peggle2::mm::ui_ext::kLayoutPip1 + 16u * i + 4,
                  uint32_t(peggle2::mm::ui_ext::kPs4Pips[i][1]));
        }
        g.set32(layout + peggle2::mm::ui_ext::kLayoutOptions,
                uint32_t(peggle2::mm::ui_ext::kPs4Options[0]));
        g.set32(layout + peggle2::mm::ui_ext::kLayoutOptions + 4,
                uint32_t(peggle2::mm::ui_ext::kPs4Options[1]));
      }
    }
  }

  __imp__sub_82207658(ctx, base);

  if (layout_ready && Guest::Plausible(self)) {
    peggle2::mm::ui_ext::RegGuard reg_guard(ctx);
    const Guest g{ctx, base};
    const uint32_t head = g.u32(self + 536);
    const uint32_t panel = g.u32(self + 32 + 8);
    // Walk doubly-linked sentinel list and place buttons 5..6 via hooked sub_822346A8.
    (void)panel;
    uint32_t guard = 0;
    for (uint32_t node = Guest::Plausible(head) ? g.u32(head) : 0;
         Guest::Plausible(node) && node != head && guard < 32; node = g.u32(node), ++guard) {
      const uint32_t id = g.u32(node + 12);
      if (id >= peggle2::mm::kLobbyMasters && id < peggle2::mm::ui_ext::g_lobby_buttons) {
        const uint32_t ph = peggle2::mm::ui_ext::PlaceholderForButton(id);
        if (!Guest::Plausible(ph)) continue;
        const uint32_t anchor = node + 16 + peggle2::mm::ui_ext::kButtonAnchor;
        ctx.r3.u64 = self + 40;
        ctx.r4.u64 = anchor;
        ctx.r5.u64 = ph;
        sub_822346A8(ctx, base);
      }
    }
  }
}

// 11. Layout widget placer: guard null placeholders & scale PS4 lobby row buttons.
REX_HOOK_RAW(sub_822346A8) {
  if (peggle2::mm::IsModConfigured() && REXCVAR_GET(peggle2_dlc_mp_masters)) {
    const uint32_t placeholder = ctx.r5.u32;
    if (!placeholder) return;
    if (peggle2::mm::ui_ext::IsRowPlaceholder(placeholder)) {
      peggle2::mm::ui_ext::ScaleLobbyButton(
          Guest{ctx, base}, ctx.r4.u32 - peggle2::mm::ui_ext::kButtonAnchor);
    }
  }
  __imp__sub_822346A8(ctx, base);
}

// 12. Async guest texture row-copy job (telemetry / verification pass-through).
REX_HOOK_RAW(sub_8245E890) {
  __imp__sub_8245E890(ctx, base);
  peggle2::mm::g_texture_writes.fetch_add(1, std::memory_order_relaxed);
}

// Optional diagnostic audio & log hooks (no-op unless peggle2_dlc_log=true).
REX_HOOK_RAW(sub_8252FC18) {
  if (!peggle2::mm::LogEnabled()) {
    __imp__sub_8252FC18(ctx, base);
    return;
  }
  const Guest g{ctx, base};
  const uint32_t inst = ctx.r3.u32;
  const uint32_t src = Guest::Plausible(inst) ? g.u32(inst + 100) : 0;
  const uint32_t plugin = Guest::Plausible(src) ? g.u32(src + 24) : 0;
  __imp__sub_8252FC18(ctx, base);
  static std::atomic<int> logged{0};
  if (logged.fetch_add(1) < 20) {
    REXLOG_INFO("[mm/audio] Wwise source factory plugin=0x{:08X} -> 0x{:08X}", plugin, ctx.r3.u32);
  }
}

REX_HOOK_RAW(sub_8256FEB8) {
  __imp__sub_8256FEB8(ctx, base);
  if (peggle2::mm::LogEnabled() && ctx.r3.u32 != 1) {
    REXLOG_WARN("[mm/audio] PCM bank voice start returned {} (expected 1)", ctx.r3.u32);
  }
}

REX_HOOK_RAW(sub_8236EF40) {
  __imp__sub_8236EF40(ctx, base);
}

REX_HOOK_RAW(sub_8236EFB8) {
  __imp__sub_8236EFB8(ctx, base);
}
