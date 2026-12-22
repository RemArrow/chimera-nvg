// Chimera NVG - GML plugin (com.remarrow.chimera).
//
// The Chimera quad-tube goggle as new Night Vision entries. Underneath each is the game's own GPNVG-18 entry
// (actor, flip lever, power, post-process); while worn the outfit holds that stock goggle with the colour name
// "Chimera", so saves and the network understand it, and without this plugin it loads as a plain GPNVG-18.
//
// Each side is its own pod: squeeze grip with a hand on it and swing it up or down (or just tap it to toggle).
// Night vision shows only in the eye whose pod is down. The bridge in the middle still flips the whole goggle.
//
// On bodies (yours, the kit station's mannequin, other players who have this plugin) the game bakes all gear
// into one mesh, so while a Chimera is worn the stock goggle is left out of that bake and the model hangs on the
// head bone instead. Pod positions are not sent over the network: other players' pods show down.
#include <GML/GML.hpp>
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

using namespace gml;

GML_PLUGIN("com.remarrow.chimera", "Chimera NVG", "0.1.1");

struct V3 { double x = 0, y = 0, z = 0; };
static V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
static V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
static V3 operator*(V3 a, double s) { return {a.x * s, a.y * s, a.z * s}; }
static V3 Cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
static double Len(V3 a) { return std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z); }
struct Rot { double pitch = 0, yaw = 0, roll = 0; };
struct Quat { double x = 0, y = 0, z = 0, w = 1; };
static constexpr double kPi = 3.14159265358979323846, kDeg = kPi / 180;

static Quat ToQuat(Rot r) {  // FRotator::Quaternion
    double sp = std::sin(r.pitch * kDeg / 2), cp = std::cos(r.pitch * kDeg / 2);
    double sy = std::sin(r.yaw * kDeg / 2), cy = std::cos(r.yaw * kDeg / 2);
    double sr = std::sin(r.roll * kDeg / 2), cr = std::cos(r.roll * kDeg / 2);
    return {cr * sp * sy - sr * cp * cy, -cr * sp * cy - sr * cp * sy, cr * cp * sy - sr * sp * cy, cr * cp * cy + sr * sp * sy};
}
static V3 Rotate(Quat q, V3 v) {
    V3 u{q.x, q.y, q.z};
    V3 t = Cross(u, v) * 2;
    return v + t * q.w + Cross(u, t);
}
static V3 Unrotate(Quat q, V3 v) { return Rotate({-q.x, -q.y, -q.z, q.w}, v); }

// ------------------------------------------------------------------ the goggle's numbers (model space, cm)

// Side 0 = the wearer's left, 1 = right. A pod is modelled down (side by side) and swings up about an X axis.
static double Sign(int side) { return side ? 1.0 : -1.0; }
static V3 Hinge(int side) { return {-2.0, Sign(side) * 2.15, 0}; }
static Rot PodRot(int side, double up) { return {0, 0, -Sign(side) * 90 * up}; }
static V3 Swung(int side, double up, V3 p) { return Hinge(side) + Rotate(ToQuat(PodRot(side, up)), p - Hinge(side)); }
static V3 Grab(int side) { return {1.0, Sign(side) * 8.0, -4.4}; }  // where a hand takes hold, pod down
// The model against the game's lens mesh: its eyepieces where the stock eyepieces are.
static const V3 kFromLenses{2.3, 0, -3.5};

// ------------------------------------------------------------------ engine helpers

static double s_now = 0;

static bool Is(Object o, const char* cls) {
    GUClass* c = o ? FindClass(cls) : nullptr;
    return c && o.IsA(c);
}
static Object Pawn() {
    Params p(Lib("GameplayStatics"), "GetPlayerPawn");
    p.SetObj("WorldContextObject", Object(API->WorldContext())).Set("PlayerIndex", (int32_t)0).Call();
    return p.Return<GUObject*>();
}
static Object GearManager(Object pawn) {
    GUClass* c = pawn ? FindClass("BP_GearManagerComponent_C") : nullptr;
    if (!c) return {};
    Params p(pawn, "GetComponentByClass");
    p.Set("ComponentClass", c).Call();
    return p.Return<GUObject*>();
}
static void Attach(Object c, Object parent, uint8_t rule) {  // 0 KeepRelative, 2 SnapToTarget
    Params at(c, "K2_AttachToComponent");
    at.SetObj("Parent", parent).Set("SocketName", uint64_t(0)).Set("LocationRule", rule).Set("RotationRule", rule)
        .Set("ScaleRule", rule).Set("bWeldSimulatedBodies", false).Call();
}
static void SetRel(Object c, V3 loc, Rot rot = {}) {
    Params p(c, "K2_SetRelativeLocationAndRotation");
    p.Set("NewLocation", loc).Set("NewRotation", rot).Set("bSweep", false).Set("bTeleport", true).Call();
}
static void SetHidden(Object c, bool hidden) {
    if (!c) return;
    Params p(c, "SetHiddenInGame");
    p.Set("NewHidden", hidden).Set("bPropagateToChildren", false).Call();
}
static void SetVisible(Object c, bool on) {
    if (!c || c.GetBool("bVisible") == on) return;
    Params p(c, "SetVisibility");
    p.Set("bNewVisibility", on).Set("bPropagateToChildren", false).Call();
}
static V3 CompLoc(Object c) { Params p(c, "K2_GetComponentLocation"); p.Call(); return p.Return<V3>(); }
static Rot CompRot(Object c) { Params p(c, "K2_GetComponentRotation"); p.Call(); return p.Return<Rot>(); }
static uint64_t NameOf(const char* s) { return API->MakeName(s); }

// The value for `key` in a TMap<EGearItem, V> property of `obj`, or nullptr.
static uint8_t* MapValue(Object obj, const char* prop, uint8_t key) {
    GFProperty* mp = obj ? API->FindProperty(obj.Struct(), prop) : nullptr;
    void* map = obj ? obj.PropPtr(prop) : nullptr;
    if (!mp || !map) return nullptr;
    struct Ctx { uint8_t key; uint8_t* found; } ctx{key, nullptr};
    API->MapForEach(map, mp, [](void* u, void* k, void* v) -> int {
        auto* c = (Ctx*)u;
        if (*(uint8_t*)k != c->key) return 0;
        c->found = (uint8_t*)v;
        return 1;
    }, &ctx);
    return ctx.found;
}

static ConfigEntry<bool> s_cfgEnabled;
static ConfigEntry<float> s_cfgReach;
static ConfigEntry<std::string> s_cfgLastPick;

// ------------------------------------------------------------------ the meshes

static GUObject* s_mats[4] = {};  // tan, black, steel, glass
static GUObject *s_bridge = nullptr, *s_pod[2] = {}, *s_lens[2] = {};
static GUObject* s_mount[2] = {};  // on bodies: the helmet arm, lowered and stowed
static bool s_assetsTried = false, s_assetsOk = false;

static GUObject* Mid(GUObject* parent, float r, float g, float b, float metal, float rough) {
    GUObject* m = parent ? API->CreateMaterialInstance(parent) : nullptr;
    if (!m) return nullptr;
    API->KeepAlive(m);
    float c[4] = {r, g, b, 1};
    API->SetMaterialVector(m, "BaseColorFactor", c);
    API->SetMaterialScalar(m, "MetallicFactor", metal);
    API->SetMaterialScalar(m, "RoughnessFactor", rough);
    return m;
}

static GUObject* Import(const char* file) {
    static const char* groups[] = {"tan", "black", "steel", "glass"};
    GML_MeshImport o{};
    o.size = sizeof o;
    o.axis = GML_AXIS_UNREAL;
    o.flipWinding = -1;
    o.materialCount = 4;
    o.materialNames = groups;
    o.materials = s_mats;
    std::wstring path = std::wstring(API->PluginDir(Self)) + L"\\Assets\\";
    for (const char* p = file; *p; p++) path += (wchar_t)*p;
    GUObject* m = API->ImportDynamicMesh(path.c_str(), &o);
    if (!m) Error("could not load Assets/{}", file);
    else API->KeepAlive(m);
    return m;
}

static bool BuildAssets() {
    if (s_assetsTried) return s_assetsOk;
    s_assetsTried = true;
    GUObject* opaque = LoadObject("/InterchangeAssets/gltf/MaterialInstances/MI_Default_Opaque_DS.MI_Default_Opaque_DS").ptr;
    if (!opaque) opaque = LoadObject("/InterchangeAssets/gltf/M_Default.M_Default").ptr;
    if (!opaque) { Error("the engine's glTF materials are missing"); return false; }
    s_mats[0] = Mid(opaque, 0.23f, 0.14f, 0.065f, 0.1f, 0.55f);  // FDE
    s_mats[1] = Mid(opaque, 0.012f, 0.013f, 0.015f, 0.3f, 0.45f);
    s_mats[2] = Mid(opaque, 0.18f, 0.17f, 0.16f, 1.0f, 0.35f);
    s_mats[3] = Mid(opaque, 0.008f, 0.025f, 0.14f, 0.85f, 0.04f);  // coated glass
    s_bridge = Import("bridge.obj");
    s_pod[0] = Import("pod_l.obj");
    s_pod[1] = Import("pod_r.obj");
    s_lens[0] = Import("lens_l.obj");
    s_lens[1] = Import("lens_r.obj");
    s_mount[0] = Import("mount_down.obj");
    s_mount[1] = Import("mount_up.obj");
    s_assetsOk = s_mount[0] && s_mount[1] && s_bridge && s_pod[0] && s_pod[1] && s_lens[0] && s_lens[1];
    Log("assets {}", s_assetsOk ? "ready" : "INCOMPLETE");
    return s_assetsOk;
}

// ------------------------------------------------------------------ the gear menu entries

static constexpr uint8_t kCatNightVision = 19;  // EGearItem
static const char* kTag = "Chimera";

static const char* kDonors[] = {
    "/Game/Characters/Data/DA_NightVision_GPNVG18_Green.DA_NightVision_GPNVG18_Green",
    "/Game/Characters/Data/DA_NightVision_GPNVG18_WhitePhos.DA_NightVision_GPNVG18_WhitePhos",
    "/Game/Characters/Data/DA_NightVision_GPNVG18_WhiteFilmless.DA_NightVision_GPNVG18_WhiteFilmless",
};
static const char* kPhosphor[] = {"Green", "White Phos", "White Filmless"};
static constexpr int kDonorCount = 3;

static Object DonorObj(int i) {
    static GUObject* d[kDonorCount] = {};
    if (i < 0 || i >= kDonorCount) return {};
    if (!d[i] || !API->IsValid(d[i])) d[i] = LoadObject(kDonors[i]).ptr;
    return d[i];
}
static int DonorIndex(GUObject* data) {
    for (int i = 0; data && i < kDonorCount; i++)
        if (DonorObj(i).ptr == data) return i;
    return -1;
}

static GUObject* s_stockMesh[kDonorCount][2] = {};
static bool s_blank[kDonorCount] = {};
static void Bake(int donor, bool leaveOut);  // "on bodies"
static GUObject* StockMesh(int donor);
static void Buzz(int hand, float strength, double seconds);
static void Click();
static double s_buzzOff[2] = {};

static GUObject* s_entries[kDonorCount] = {};
static int EntryIndex(GUObject* item) {
    for (int i = 0; item && i < kDonorCount; i++)
        if (s_entries[i] == item) return i;
    return -1;
}

// FGearItemStruct: {UOutfitItem_C* Data; FName SelectedColor}, Blueprint-mangled names.
static int GearOff(const char* field, int fallback) {
    GUStruct* s = (GUStruct*)API->FindObject("/Game/Gameplay/Customization/GearItemStruct.GearItemStruct");
    GML_PropInfo i;
    return s && API->GetPropertyInfo(API->FindProperty(s, field), &i) ? i.offset : fallback;
}
static int GearDataOff() { static int off = GearOff("Data", 0); return off; }
static int GearColorOff() { static int off = GearOff("SelectedColor", 8); return off; }

static std::string TextOf(Object o, const char* prop) {
    char b[160] = "";
    if (void* t = o.PropPtr(prop)) API->TextToString(t, b, sizeof b);
    return b;
}

static GUObject* s_icon = nullptr;

static GUObject* MakeEntry(Object gi, int donor) {
    Object d = DonorObj(donor);
    GUClass* cls = FindClass("OutfitItem_NightVision_C");
    if (!d || !cls) return nullptr;
    Object item = NewObject(cls, gi);
    if (!item) return nullptr;
    for (const char* p : {"EnabledMesh", "NVGClass", "PPMaterial", "CustomIcon"}) item.Set(p, d.Get<GUObject*>(p));
    item.Set("Mesh", StockMesh(donor));
    item.Set("Category", kCatNightVision);
    if (!s_icon) {
        std::wstring path = std::wstring(API->PluginDir(Self)) + L"\\Assets\\icon.png";
        if ((s_icon = API->ImportTexture(path.c_str()))) API->KeepAlive(s_icon);
        else Warn("Assets/icon.png did not load - the menu shows the stock picture");
    }
    item.Set("CustomIconSize", d.Get<double>("CustomIconSize"));
    item.Set("bUseEyesOnlyFace", d.Get<bool>("bUseEyesOnlyFace"));
    std::string sub = TextOf(d, "Subtitle");
    if (sub.empty()) sub = kPhosphor[donor];
    uint8_t text[16];
    if (API->MakeText("Chimera", text)) std::memcpy(item.PropPtr("DisplayName"), text, 16);
    if (API->MakeText(sub.c_str(), text)) std::memcpy(item.PropPtr("Subtitle"), text, 16);
    API->KeepAlive(item.ptr);
    return item.ptr;
}

// The game builds its gear lists in Blueprint (not hookable), so ours are added by polling.
static void AddEntries() {
    Object gi(API->WorldContext());
    uint8_t* v = gi ? MapValue(gi, "OutfitItems", kCatNightVision) : nullptr;
    GUStruct* s = (GUStruct*)API->FindObject("/Game/Gameplay/Customization/OutfitItemList.OutfitItemList");
    GML_PropInfo info;
    if (!v || !s || !API->GetPropertyInfo(API->FindProperty(s, "Items"), &info)) return;
    TArrayView<GUObject*> list{(GML_TArray*)(v + info.offset)};
    for (int i = 0; i < kDonorCount; i++) {
        if (!s_entries[i] || !API->IsValid(s_entries[i])) s_entries[i] = MakeEntry(gi, i);
        if (s_entries[i] && !list.Contains(s_entries[i]) && list.Add(s_entries[i])) Log("added 'Chimera' ({}) to Night Vision", kPhosphor[i]);
    }
}

static void WearColor(Object gm, Object data, const char* color) {
    if (!gm || !data) return;
    uint8_t buf[16] = {};
    *(GUObject**)(buf + GearDataOff()) = data.ptr;
    *(uint64_t*)(buf + GearColorOff()) = NameOf(color);
    if (int d = DonorIndex(data.ptr); d >= 0) Bake(d, std::strcmp(color, kTag) == 0);
    Params p(gm, "SetOutfitItem");
    std::memcpy(p.Ptr("GearItem"), buf, 16);
    p.Call();
    Log("wear {} '{}'", data.Name(), color);
}

// Which of ours (donor index) the local player's outfit holds, or -1.
static int Worn(Object gm, GUObject** data = nullptr) {
    uint8_t* v = gm ? MapValue(gm, "GearByCategory", kCatNightVision) : nullptr;
    if (!v) return -1;
    GUObject* d = *(GUObject**)(v + GearDataOff());
    if (data) *data = d;
    static uint64_t tag = NameOf(kTag);
    return *(uint64_t*)(v + GearColorOff()) == tag ? DonorIndex(d) : -1;
}

// The tag lives only in the gear manager's map: a respawn, level change or camo recolour brings back the plain
// goggle. The pick is remembered and put back when the same stock goggle shows up untagged.
static int s_pickDonor = -1;
static double s_reloadUntil = 0, s_retryAt = 0;
static GUObject* s_lastPawn = nullptr;
static bool s_wasOurs = false;

static void Remember(int donor) {
    if (donor == s_pickDonor) return;
    s_pickDonor = donor;
    s_cfgLastPick.Set(donor >= 0 ? std::to_string(donor) : std::string());
}

static void KeepWorn() {
    Object me = Pawn();
    if (me.ptr != s_lastPawn) { s_lastPawn = me.ptr; s_reloadUntil = s_now + 15; s_wasOurs = false; }
    Object gm = GearManager(me);
    GUObject* data = nullptr;
    int worn = Worn(gm, &data);
    if (int e = EntryIndex(data); e >= 0) { WearColor(gm, DonorObj(e), kTag); return; }  // put on some other way
    if (worn >= 0) { Remember(worn); s_wasOurs = true; return; }
    bool was = s_wasOurs;
    s_wasOurs = false;
    if (s_pickDonor < 0 || !data || DonorIndex(data) != s_pickDonor || (!was && s_now >= s_reloadUntil) || s_now < s_retryAt) return;
    s_retryAt = s_now + 2;
    WearColor(gm, DonorObj(s_pickDonor), kTag);
}

// A tile's press: for ours the tile briefly carries the stock goggle, so the menu puts that on by the game's own
// path; straight after, it goes on again with our tag.
static GUObject *s_tile = nullptr, *s_tileItem = nullptr, *s_plain = nullptr;

// A tile draws the item's mesh. Stock goggles need theirs back for that moment; ours shows its own picture.
static void HookPictures() {
    static int lent = -1;
    Hook("WB_CustomizationItem_C:GetBrush",
         [](Object tile, GUFunction*, void*) {
             int d = DonorIndex(tile.Get<GUObject*>("OutfitItem"));
             lent = d >= 0 && s_blank[d] ? d : -1;
             if (lent >= 0) DonorObj(lent).Set("Mesh", s_stockMesh[lent][0]);
             return false;
         },
         [](Object tile, GUFunction* fn, void* params) {
             if (lent >= 0) { DonorObj(lent).Set("Mesh", (GUObject*)nullptr); lent = -1; }
             if (!s_icon || EntryIndex(tile.Get<GUObject*>("OutfitItem")) < 0) return;
             GFProperty* ret = API->FindProperty((GUStruct*)fn, "ReturnValue");
             GML_PropInfo brush{}, resource{};
             if (!ret || !API->GetPropertyInfo(ret, &brush) || !brush.structType) return;
             GFProperty* res = API->FindProperty(brush.structType, "ResourceObject");
             if (res && API->GetPropertyInfo(res, &resource))
                 *(GUObject**)((uint8_t*)params + brush.offset + resource.offset) = s_icon;
         });
}

static void HookTiles() {
    HookPictures();
    Hook("WB_CustomizationItem_C:BndEvt__WB_CustomizationItem_Button_46_K2Node_ComponentBoundEvent_1_OnButtonPressedEvent__DelegateSignature",
         [](Object tile, GUFunction*, void*) {
             s_tile = s_tileItem = s_plain = nullptr;
             GUObject* picked = tile.Get<GUObject*>("OutfitItem");
             // Whatever is picked, the game must see the stock goggle's own meshes, unless it is ours.
             for (int d = 0; d < kDonorCount; d++) Bake(d, false);
             if (int e = EntryIndex(picked); e >= 0) Bake(e, true);
             if (int e = EntryIndex(picked); e >= 0) {
                 s_tile = tile.ptr;
                 s_tileItem = picked;
                 tile.Set("OutfitItem", DonorObj(e).ptr);
             } else if (picked && Object(picked).Get<uint8_t>("Category") == kCatNightVision) {
                 Remember(-1);
                 s_plain = picked;
             }
             return false;
         },
         [](Object tile, GUFunction*, void*) {
             Object gm = GearManager(Pawn());
             if (s_tile == tile.ptr && s_tile) {
                 tile.Set("OutfitItem", s_tileItem);
                 int e = EntryIndex(s_tileItem);
                 s_tile = nullptr;
                 if (e >= 0) { WearColor(gm, DonorObj(e), kTag); Remember(e); }
                 return;
             }
             // The game keeps an item's colour when put on again with none: a plain GPNVG picked over ours
             // gets a colour that means nothing.
             GUObject* data = nullptr;
             if (s_plain && Worn(gm, &data) >= 0 && data == s_plain) WearColor(gm, s_plain, "Plain");
             s_plain = nullptr;
         });
}

// ------------------------------------------------------------------ on the head

struct Pod {
    Object comp, lens;
    double up = 0;       // 0 down (in front of the eye), 1 swung up
    double target = 0;
};
static Object s_actor, s_lever, s_stockLens, s_stockLocal, s_bridgeComp;
static Pod s_pods[2];
static V3 s_off;  // model space -> lever space
// The stock goggle's inside (M_HideLens): it discards itself wherever a powered lens is behind it, which is how
// you see through a solid goggle. A part in front of an eye wears it; otherwise it wears the Chimera's colours.
static GUObject* s_seeThrough = nullptr;
static bool s_leverDenied = false;

struct Hand { int pod = -1; bool down = false; double startHand = 0, startUp = 0, moved = 0; bool clicking = false; int clickPod = 0; };
static Hand s_hands[2];
static double s_fakeGrip[2] = {-1, -1};  // tests
static V3 s_fakeHand[2];

static void Destroy(Object c) {
    if (!c || !API->IsValid(c.ptr)) return;
    Params p(c, "K2_DestroyComponent");
    p.SetObj("Object", c).Call();
}

// Every piece Hands() and Pose() call into is still there. While a map is torn down the collector frees the pieces
// one by one, so the actor alone being alive says nothing about its components.
static bool Fitted() {
    if (!s_actor || !s_lever || !s_stockLens || !s_bridgeComp) return false;
    for (auto& p : s_pods)
        if (!p.comp || !p.lens) return false;
    return true;
}

// Lets go of a goggle without calling into it.
static void Forget() {
    s_actor = s_lever = s_stockLens = s_stockLocal = s_bridgeComp = Object();
    for (auto& p : s_pods) p.comp = p.lens = Object();
    for (auto& h : s_hands) h = Hand{};
    s_leverDenied = false;
}

static void Undress() {
    if (s_actor && API->IsValid(s_actor.ptr)) {
        Destroy(s_bridgeComp);
        for (auto& p : s_pods) { Destroy(p.comp); Destroy(p.lens); }
        SetHidden(s_lever, false);
        SetHidden(s_stockLens, false);
        SetHidden(s_stockLocal, false);
        if (s_leverDenied && s_lever) s_lever.SetBool("bDenyGripping", false);
    }
    Forget();
}

static Object AddMesh(Object actor, GUObject* mesh, GUObject* const* mats, int count) {
    Object c = API->AddDynamicMeshComponent(actor.ptr, mesh, mats, count);
    if (c) {
        Params sh(c, "SetCastShadow");
        sh.Set("NewCastShadow", false).Call();
        Params own(c, "SetOnlyOwnerSee");  // like the stock goggle: others see the character's GPNVG
        own.Set("bNewOnlyOwnerSee", true).Call();
    }
    return c;
}

static void Dress(Object nvg) {
    Undress();
    if (!BuildAssets()) return;
    Object lever = nvg.GetObj("NVG"), lens = nvg.GetObj("Lenses");
    if (!lever || !lens) return;
    Params gm(lens, "GetMaterial");
    gm.Set("ElementIndex", (int32_t)0).Call();
    GUObject* lensMat = gm.Return<GUObject*>();
    s_seeThrough = LoadObject("/Game/Gameplay/Tacticals/NightVision/Types/GPNVG18/Materials/MI_GPNVG18_Interior.MI_GPNVG18_Interior").ptr;
    if (s_seeThrough) API->KeepAlive(s_seeThrough);
    Log("see-through material {}", s_seeThrough ? Object(s_seeThrough).Name() : "MISSING");
    V3 lensOff = Unrotate(ToQuat(CompRot(lever)), CompLoc(lens) - CompLoc(lever));
    Rot lr = CompRot(lever), er = CompRot(lens);
    s_off = lensOff + kFromLenses;
    s_actor = nvg;
    s_lever = lever;
    s_stockLens = lens;
    s_bridgeComp = AddMesh(nvg, s_bridge, s_mats, 4);
    Attach(s_bridgeComp, lever, 2);
    SetRel(s_bridgeComp, s_off);
    GUObject* lensMats[4] = {lensMat, lensMat, lensMat, lensMat};
    for (int i = 0; i < 2; i++) {
        Pod& p = s_pods[i];
        p.comp = AddMesh(nvg, s_pod[i], s_mats, 4);
        Attach(p.comp, lever, 2);
        p.lens = AddMesh(nvg, s_lens[i], lensMats, 4);
        Attach(p.lens, lens, 2);
        p.lens.SetBool("bRenderInDepthPass", false);
        Params mp(p.lens, "SetRenderInMainPass");  // a mask only: it writes custom depth and is never seen
        mp.Set("bValue", false).Call();
        Params st(p.lens, "SetCustomDepthStencilValue");
        st.Set("Value", (int32_t)250).Call();
    }
    SetHidden(lever, true);
    SetHidden(lens, true);
    s_stockLocal = nvg.GetObj("LocalMesh");  // the game's first-person copy of the goggle
    SetHidden(s_stockLocal, true);
    Log("fitted on {}: lens offset ({:.2f}, {:.2f}, {:.2f}), lever rot ({:.1f},{:.1f},{:.1f}) lens rot ({:.1f},{:.1f},{:.1f}), lens material {}",
        nvg.Name(), lensOff.x, lensOff.y, lensOff.z, lr.pitch, lr.yaw, lr.roll, er.pitch, er.yaw, er.roll,
        lensMat ? Object(lensMat).Name() : "none");
}

static void Skin(Object comp, bool seeThrough) {
    Params g(comp, "GetMaterial");
    g.Set("ElementIndex", (int32_t)0).Call();
    if ((g.Return<GUObject*>() == s_seeThrough) == seeThrough) return;
    for (int i = 0; i < 4; i++) {
        Params m(comp, "SetMaterial");
        m.Set("ElementIndex", (int32_t)i).SetObj("Material", Object(seeThrough ? s_seeThrough : s_mats[i])).Call();
    }
}

// Poses the pods and keeps each eye's night vision following its pod (and the goggle's power).
static void Pose() {
    bool powered = s_stockLens.GetBool("bRenderCustomDepth");
    for (int i = 0; i < 2; i++) {
        Pod& p = s_pods[i];
        Rot r = PodRot(i, p.up);
        SetRel(p.comp, s_off + Hinge(i) - Rotate(ToQuat(r), Hinge(i)), r);
        bool see = p.up < 0.15;
        if (s_seeThrough) Skin(p.comp, see && powered);
        SetVisible(p.lens, see);
        if (p.lens.GetBool("bRenderCustomDepth") != (see && powered)) {
            Params cd(p.lens, "SetRenderCustomDepth");
            cd.Set("bValue", see && powered).Call();
        }
    }
    if (s_seeThrough) Skin(s_bridgeComp, powered && (s_pods[0].up < 0.15 || s_pods[1].up < 0.15));
}

static double GripPull(Object pawn, int hand) {
    if (s_fakeGrip[hand] >= 0) return s_fakeGrip[hand];
    Params p(pawn, "GetInputAxisValue");
    p.Set("InputAxisName", NameOf(hand ? "RightGripPull" : "LeftGripPull")).Call();
    return p.Return<float>();
}

static void Hands(double dt) {
    Object me = Pawn();
    if (!me) return;
    Quat q = ToQuat(CompRot(s_lever));
    V3 origin = CompLoc(s_lever);
    bool atPod = false;
    for (int h = 0; h < 2; h++) {
        Hand& hand = s_hands[h];
        Object mc = me.GetObj(h ? "RightMotionController" : "LeftMotionController");
        if (!mc) continue;
        V3 at = s_fakeGrip[h] >= 0 ? s_fakeHand[h] : Unrotate(q, CompLoc(mc) - origin) - s_off;  // model space
        int over = -1;
        double best = s_cfgReach.Value();
        for (int i = 0; i < 2; i++)
            if (double d = Len(at - Swung(i, s_pods[i].up, Grab(i))); d < best) { best = d; over = i; }
        atPod |= over >= 0;
        double pull = GripPull(me, h);
        bool down = pull > (hand.down ? 0.35 : 0.6);
        bool pressed = down && !hand.down;
        hand.down = down;
        if (pressed && over >= 0 && s_hands[1 - h].pod != over) {
            hand.pod = over;
            V3 rel = at - Hinge(over);
            hand.startHand = std::atan2(rel.z, Sign(over) * rel.y) / kDeg;  // rises as the hand goes up and in
            hand.startUp = s_pods[over].up;
            hand.moved = 0;
            Buzz(h, 0.35f, 0.04);
            Log("{} hand took the {} pod", h ? "right" : "left", over ? "right" : "left");
        }
        if (hand.pod < 0) continue;
        Pod& pod = s_pods[hand.pod];
        if (down) {
            V3 rel = at - Hinge(hand.pod);
            double turn = std::atan2(rel.z, Sign(hand.pod) * rel.y) / kDeg - hand.startHand;
            turn = std::remainder(turn, 360.0);
            hand.moved = std::max(hand.moved, std::fabs(turn));
            if (hand.moved > 8) pod.up = pod.target = std::clamp(hand.startUp + turn / 90, 0.0, 1.0);
        } else {
            // Let go: a tap toggles, a swing settles at the nearer end.
            pod.target = hand.moved > 8 ? (pod.up > 0.5 ? 1 : 0) : (hand.startUp > 0.5 ? 0 : 1);
            Log("{} pod {}", hand.pod ? "right" : "left", pod.target > 0.5 ? "up" : "down");
            hand.clicking = true;
            hand.clickPod = hand.pod;
            hand.pod = -1;
        }
    }
    for (int i = 0; i < 2; i++) {
        Pod& p = s_pods[i];
        if (s_hands[0].pod == i || s_hands[1].pod == i) continue;
        p.up += std::clamp(p.target - p.up, -dt * 6, dt * 6);
    }
    for (int h = 0; h < 2; h++) {
        Hand& hand = s_hands[h];
        if (hand.clicking && std::fabs(s_pods[hand.clickPod].up - s_pods[hand.clickPod].target) < 0.01) {
            hand.clicking = false;
            Click();
            Buzz(h, 0.7f, 0.06);
        }
        if (s_buzzOff[h] > 0 && s_now >= s_buzzOff[h]) Buzz(h, 0, 0);
    }
    // A hand on a pod must not take the game's lever (the whole goggle) as well.
    bool deny = atPod || s_hands[0].pod >= 0 || s_hands[1].pod >= 0;
    if (deny != s_leverDenied) {
        s_leverDenied = deny;
        s_lever.SetBool("bDenyGripping", deny);
    }
}

// ------------------------------------------------------------------ on bodies

// The stock goggle is baked into the body from its item's Mesh / EnabledMesh. Blank them while every wearer of
// that item wears it as a Chimera; put them back the moment somebody wears it plain (or picks it in the menu).
static const char* kMeshProps[] = {"Mesh", "EnabledMesh"};

static GUObject* StockMesh(int donor) {
    return s_blank[donor] ? s_stockMesh[donor][0] : DonorObj(donor).Get<GUObject*>("Mesh");
}

static void Bake(int donor, bool leaveOut) {
    Object d = DonorObj(donor);
    if (!d || s_blank[donor] == leaveOut) return;
    for (int k = 0; k < 2; k++) {
        if (leaveOut) {
            s_stockMesh[donor][k] = d.Get<GUObject*>(kMeshProps[k]);
            if (s_stockMesh[donor][k]) API->KeepAlive(s_stockMesh[donor][k]);
            d.Set(kMeshProps[k], (GUObject*)nullptr);
        } else d.Set(kMeshProps[k], s_stockMesh[donor][k]);
    }
    s_blank[donor] = leaveOut;
}

// What a gear manager wears in the Night Vision slot: its own map, else what the host replicated (other players).
static bool Wearing(Object gm, GUObject** data, uint64_t* color) {
    if (uint8_t* v = MapValue(gm, "GearByCategory", kCatNightVision)) {
        *data = *(GUObject**)(v + GearDataOff());
        *color = *(uint64_t*)(v + GearColorOff());
        return true;
    }
    GFProperty* prop = gm ? API->FindProperty(gm.Struct(), "ReplicatedGear") : nullptr;
    auto* arr = prop ? (GML_TArray*)gm.PropPtr("ReplicatedGear") : nullptr;
    GML_PropInfo ai{}, ei{};
    if (!arr || !API->GetPropertyInfo(prop, &ai) || !ai.inner || !API->GetPropertyInfo(ai.inner, &ei)) return false;
    for (int i = 0; i < arr->Num; i++) {
        uint8_t* e = (uint8_t*)arr->Data + (size_t)i * ei.size;
        if (DonorIndex(*(GUObject**)(e + GearDataOff())) >= 0) {
            *data = *(GUObject**)(e + GearDataOff());
            *color = *(uint64_t*)(e + GearColorOff());
            return true;
        }
    }
    return false;
}

struct Body {
    Object gm, comp;          // whose goggle, and the body component showing it
    Object parts[5];          // bridge, left pod, right pod, arm lowered, arm stowed
    bool mine = false;
};
static std::vector<Body> s_bodies;

static void Drop(Body& b) {
    for (auto& p : b.parts) { Destroy(p); p = Object(); }
}

// Every character wearing ours, and every component that shows its body (its own, and the mannequin's copy).
static void FindBodies() {
    GUClass* player = FindClass("BP_PlayerCharacter_C");
    GUClass* skinned = FindClass("SkeletalMeshComponent");
    if (!player || !skinned) return;
    static uint64_t tag = NameOf(kTag);
    struct Who { Object pawn, gm; };
    std::vector<Who> wearers;
    std::vector<Object> comps;
    bool ours[kDonorCount] = {}, plain[kDonorCount] = {};
    for (int i = 0, n = API->ObjectCount(); i < n; i++) {
        GUObject* o = API->ObjectAt(i);
        if (!o) continue;
        bool isPawn = API->IsA(o, player), isComp = API->IsA(o, skinned);
        if ((!isPawn && !isComp) || !API->IsValid(o) || Object(o).Name().rfind("Default__", 0) == 0) continue;
        if (isComp) {
            std::string name = Object(o).Name();
            if (name == "CombinedNonLocal" || name == "Preview") comps.push_back(o);
            continue;
        }
        Object gm = GearManager(o);
        GUObject* data = nullptr;
        uint64_t color = 0;
        int d = gm && Wearing(gm, &data, &color) ? DonorIndex(data) : -1;
        if (d < 0) continue;
        if (color == tag) { ours[d] = true; wearers.push_back({o, gm}); }
        else plain[d] = true;
    }
    for (int d = 0; d < kDonorCount; d++) Bake(d, ours[d] && !plain[d]);

    Object me = Pawn();
    std::vector<Body> next;
    for (auto& who : wearers) {
        GUObject* up = who.gm.Get<GUObject*>("CombinedMesh");
        GUObject* down = who.gm.Get<GUObject*>("CombinedMesh_NVG");
        for (Object c : comps) {
            GUObject* mesh = c.Get<GUObject*>("SkinnedAsset");
            if (!mesh || (mesh != up && mesh != down)) continue;
            Body b;
            for (auto& old : s_bodies)
                if (old.comp.ptr == c.ptr && old.gm.ptr == who.gm.ptr) { b = old; old.comp = Object(); }
            b.gm = who.gm;
            b.comp = c;
            b.mine = who.pawn.ptr == me.ptr;
            next.push_back(b);
        }
    }
    for (auto& old : s_bodies)
        if (old.comp && API->IsValid(old.comp.ptr)) Drop(old);
    s_bodies = std::move(next);
}

// The third-person fit, measured from the game's own goggle meshes (body-mesh space, cm): lowered, the model sits
// with yaw 90 at kBodyAt; stowed is that rotated 124.79 degrees about X. The head bone's rest pose turns it local.
static const V3 kBodyAt{0, 18.1, 173.6};
static const Quat kStowQ{0.88619, 0, 0, 0.46333};
static const V3 kStowAt{0.02, 169.67, 265.74};
static const Quat kHeadQ{0, -0.70711, 0, 0.70711};
static const V3 kHeadAt{0, 0.663, 162.575};

static Quat Mul(Quat a, Quat b) {
    return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
            a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}
static Rot ToRot(Quat q) {  // FQuat::Rotator
    double s = q.z * q.x - q.w * q.y;
    double yaw = std::atan2(2 * (q.w * q.z + q.x * q.y), 1 - 2 * (q.y * q.y + q.z * q.z)) / kDeg;
    if (std::fabs(s) > 0.4999995) {
        double sg = s > 0 ? 1 : -1;
        return {sg * 90, yaw, std::remainder(sg * yaw - 2 * std::atan2(q.x, q.w) / kDeg, 360.0)};
    }
    return {std::asin(2 * s) / kDeg, yaw,
            std::atan2(-2 * (q.w * q.x + q.y * q.z), 1 - 2 * (q.x * q.x + q.y * q.y)) / kDeg};
}

static void PoseBodies() {
    for (auto& b : s_bodies) {
        if (!API->IsValid(b.comp.ptr) || !API->IsValid(b.gm.ptr)) continue;
        if (!b.parts[0]) {
            if (!BuildAssets()) return;
            Params ow(b.comp, "GetOwner");
            ow.Call();
            Object actor = ow.Return<GUObject*>();
            if (!actor) continue;
            GUObject* meshes[5] = {s_bridge, s_pod[0], s_pod[1], s_mount[0], s_mount[1]};
            for (int i = 0; i < 5; i++) {
                Object c = API->AddDynamicMeshComponent(actor.ptr, meshes[i], s_mats, 4);
                if (!c) continue;
                Params at(c, "K2_AttachToComponent");
                at.SetObj("Parent", b.comp).Set("SocketName", NameOf("head")).Set("LocationRule", uint8_t(0)).Set("RotationRule", uint8_t(0))
                    .Set("ScaleRule", uint8_t(0)).Set("bWeldSimulatedBodies", false).Call();
                // Seen by exactly who sees the body it hangs on.
                Params only(c, "SetOnlyOwnerSee");
                only.Set("bNewOnlyOwnerSee", b.comp.GetBool("bOnlyOwnerSee")).Call();
                Params no(c, "SetOwnerNoSee");
                no.Set("bNewOwnerNoSee", b.comp.GetBool("bOwnerNoSee")).Call();
                c.SetBool("bHiddenInSceneCapture", false);
                if (i >= 3) {  // the arm is in the body mesh's own space
                    Quat back{-kHeadQ.x, -kHeadQ.y, -kHeadQ.z, kHeadQ.w};
                    SetRel(c, Rotate(back, V3{} - kHeadAt), ToRot(back));
                }
                b.parts[i] = c;
            }
        }
        bool lowered = b.comp.Get<GUObject*>("SkinnedAsset") == b.gm.Get<GUObject*>("CombinedMesh_NVG");
        Quat yaw = ToQuat({0, 90, 0});
        Quat qm = lowered ? yaw : Mul(kStowQ, yaw);
        V3 at = lowered ? kBodyAt : Rotate(kStowQ, kBodyAt) + kStowAt;
        Quat unhead{-kHeadQ.x, -kHeadQ.y, -kHeadQ.z, kHeadQ.w};
        SetVisible(b.parts[3], lowered);
        SetVisible(b.parts[4], !lowered);
        for (int i = 0; i < 3; i++) {
            if (!b.parts[i]) continue;
            Quat qr;
            V3 o;
            if (i) {
                double up = b.mine ? s_pods[i - 1].up : 0;
                qr = ToQuat(PodRot(i - 1, up));
                o = Hinge(i - 1) - Rotate(qr, Hinge(i - 1));
            }
            SetRel(b.parts[i], Rotate(unhead, Rotate(qm, o) + at - kHeadAt), ToRot(Mul(unhead, Mul(qm, qr))));
        }
    }
}

// ------------------------------------------------------------------ feel

static void Buzz(int hand, float strength, double seconds) {
    Params pc(Lib("GameplayStatics"), "GetPlayerController");
    pc.SetObj("WorldContextObject", Object(API->WorldContext())).Set("PlayerIndex", (int32_t)0).Call();
    Object c = pc.Return<GUObject*>();
    if (!c) return;
    Params h(c, "SetHapticsByValue");
    h.Set("Frequency", strength > 0 ? 1.0f : 0.0f).Set("Amplitude", strength).Set("Hand", (uint8_t)hand).Call();
    s_buzzOff[hand] = strength > 0 ? s_now + seconds : 0;
}

// A pod reaching its stop.
static void Click() {
    static GUObject* sound = nullptr;
    if (!sound || !API->IsValid(sound)) {
        sound = LoadObject("/Game/Audio/Weapons/Geronimo_Meat_AR15/meat_ar15_selector.meat_ar15_selector").ptr;
        if (sound) API->KeepAlive(sound);
        else Warn("the click sound did not load");
    }
    if (!sound || !s_lever) return;
    Params p(Lib("GameplayStatics"), "PlaySoundAtLocation");
    p.SetObj("WorldContextObject", Object(API->WorldContext())).SetObj("Sound", Object(sound)).Set("Location", CompLoc(s_lever))
        .Set("VolumeMultiplier", 1.0f).Set("PitchMultiplier", 1.15f).Call();
}

static void Check() {
    Object gm = GearManager(Pawn());
    Object nvg = gm ? gm.GetObj("NVG") : Object();
    int worn = Worn(gm);
    // Loading an outfit can leave another goggle's actor on the head: let the game build the right one.
    if (worn >= 0 && nvg && !Is(nvg, "BP_GPNVG18_C")) {
        Params d(nvg, "K2_DestroyActor");
        d.Call();
        gm.Set("NVG", (GUObject*)nullptr);
        Params c(gm, "CheckNVG");
        c.Call();
        return;
    }
    if (worn < 0 || !nvg) { if (s_actor) Undress(); }
    else if (nvg.ptr != s_actor.ptr || !API->IsValid(s_actor.ptr)) Dress(nvg);
}

static void Tick(double dt) {
    dt = std::clamp(dt, 0.0, 0.1);
    s_now += dt;
    static double entries = 0, check = 0;
    if ((entries -= dt) <= 0) { entries = 1; AddEntries(); }
    static double bodies = 0;
    if ((check -= dt) <= 0) { check = 0.25; KeepWorn(); Check(); }
    if ((bodies -= dt) <= 0) { bodies = 0.5; FindBodies(); }
    PoseBodies();
    if (Fitted()) {
        Hands(dt);
        Pose();
    } else if (s_actor.ptr) Forget();
}

// For tests: "wear <0..2>", "pod <0|1> <up 0..1>", "hand <0|1> <grip> x y z" (model space; grip < 0 releases it
// back to the real controller), "state".
extern "C" __declspec(dllexport) void Chimera_Dev(const char* cmd) {
    int a = 0;
    double g = 0, x = 0, y = 0, z = 0;
    if (sscanf(cmd, "wear %d", &a) == 1) { WearColor(GearManager(Pawn()), DonorObj(a), kTag); Remember(a); }
    else if (sscanf(cmd, "plain %d", &a) == 1) { Remember(-1); WearColor(GearManager(Pawn()), DonorObj(a), "Plain"); }
    else if (sscanf(cmd, "pod %d %lf", &a, &g) == 2) s_pods[a & 1].target = g;
    else if (sscanf(cmd, "hand %d %lf %lf %lf %lf", &a, &g, &x, &y, &z) == 5) { s_fakeGrip[a & 1] = g; s_fakeHand[a & 1] = {x, y, z}; }
    else {
        Log("state: fitted {} pods up {:.2f} {:.2f}, lever denied {}", s_actor ? s_actor.Name() : "no", s_pods[0].up, s_pods[1].up, s_leverDenied);
        for (auto& b : s_bodies) {
            Log("state: body {} mine {} dressed {}", b.comp.Name(), b.mine, (bool)b.parts[0]);
            for (int i = 0; i < 5; i++)
                if (b.parts[i]) {
                    Params bounds(Lib("KismetSystemLibrary"), "GetComponentBounds");
                    bounds.SetObj("Component", b.parts[i]).Call();
                    V3 o = bounds.Get<V3>("Origin"), e = bounds.Get<V3>("BoxExtent"), at = CompLoc(b.comp);
                    Log("state:   part {} visible {} centre ({:.1f}, {:.1f}, {:.1f}) half ({:.1f}, {:.1f}, {:.1f})", i,
                        b.parts[i].GetBool("bVisible"), o.x - at.x, o.y - at.y, o.z - at.z, e.x, e.y, e.z);
                }
        }
    }
}

GML_AWAKE() {
    s_cfgEnabled = Config.Bind("Gear", "Enabled", true, "'Chimera' entries in the Night Vision gear (next launch).");
    s_cfgReach = Config.Bind("Hands", "Reach", 8.0f, "How close (cm) a hand must be to a pod to take hold of it.");
    s_cfgLastPick = Config.Bind("Gear", "LastPick", "", "Set by the plugin: the Chimera you last picked, put back if the game reloads the plain goggle.");
    if (!s_cfgEnabled.Value()) return 0;
    std::string pick = s_cfgLastPick.Value();
    if (pick.size() == 1 && pick[0] >= '0' && pick[0] < '0' + kDonorCount) s_pickDonor = pick[0] - '0';
    HookTiles();
    On(GML_EVENT_WORLD_BEGIN_PLAY, [](void*) {
        // The old world's actors and components are gone with it.
        Forget();
        s_bodies.clear();
        s_reloadUntil = s_now + 15;
        s_wasOurs = false;
        BuildAssets();
        AddEntries();
    });
    On(GML_EVENT_TICK, [](void* data) { Tick(data ? *(float*)data : 1.0 / 90); });
    return 0;
}
