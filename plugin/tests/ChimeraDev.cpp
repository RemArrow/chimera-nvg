// ChimeraDev - in-game test of the Chimera plugin. Test only: never leave installed.
#include <GML/GML.hpp>
#include <windows.h>
#include <cmath>
#include <cstring>
#include <string>
using namespace gml;
GML_PLUGIN("com.remarrow.chimeradev", "ChimeraDev", "0.0.1");
struct Vec { double x, y, z; };
struct Rot { double pitch, yaw, roll; };
static Object s_rt, s_cap;
static const wchar_t* kDir = L"C:\\chimerashots";

static void Dev(const std::string& c) {
    static auto fn = (void (*)(const char*))GetProcAddress(GetModuleHandleW(L"Chimera.dll"), "Chimera_Dev");
    if (fn) fn(c.c_str()); else Log("no Chimera_Dev");
}
static Object Nvg() {
    Params p(Lib("GameplayStatics"), "GetPlayerPawn");
    p.SetObj("WorldContextObject", Object(API->WorldContext())).Set("PlayerIndex", (int32_t)0).Call();
    Object pawn = p.Return<GUObject*>();
    if (!pawn) return {};
    Params gc(pawn, "GetComponentByClass");
    gc.Set("ComponentClass", FindClass("BP_GearManagerComponent_C")).Call();
    Object gm = gc.Return<GUObject*>();
    return gm ? gm.GetObj("NVG") : Object();
}
static void Capture(const std::wstring& name, Vec from) {  // the goggle alone, from `from` in lever space
    Object nvg = Nvg();
    Object lever = nvg ? nvg.GetObj("NVG") : Object();
    if (!lever) { Log("capture: no goggle"); return; }
    if (!s_rt) {
        Params rt(Lib("KismetRenderingLibrary"), "CreateRenderTarget2D");
        rt.SetObj("WorldContextObject", Object(API->WorldContext())).Set("Width", (int32_t)1200).Set("Height", (int32_t)800).Set("Format", (uint8_t)2).Call();
        s_rt = rt.Return<GUObject*>();
        Params mk(Lib("KismetMathLibrary"), "MakeTransform");
        mk.Set("Scale", Vec{1, 1, 1}).Call();
        GML_PropInfo xi;
        API->GetPropertyInfo(API->FindProperty((GUStruct*)API->FindFunction(Lib("KismetMathLibrary").Struct(), "MakeTransform"), "ReturnValue"), &xi);
        Params b(Lib("GameplayStatics"), "BeginDeferredActorSpawnFromClass");
        b.SetObj("WorldContextObject", Object(API->WorldContext())).Set("ActorClass", FindClass("SceneCapture2D")).Set("CollisionHandlingOverride", (uint8_t)1);
        std::memcpy(b.Ptr("SpawnTransform"), mk.Ptr("ReturnValue"), xi.size);
        b.Call();
        Object actor = b.Return<GUObject*>();
        Params f(Lib("GameplayStatics"), "FinishSpawningActor");
        f.SetObj("Actor", actor);
        std::memcpy(f.Ptr("SpawnTransform"), mk.Ptr("ReturnValue"), xi.size);
        f.Call();
        s_cap = actor.GetObj("CaptureComponent2D");
        s_cap.Set<GUObject*>("TextureTarget", s_rt.ptr);
        s_cap.SetBool("bCaptureEveryFrame", false);
        s_cap.Set("FOVAngle", 40.0f);
    }
    s_cap.Set<uint8_t>("PrimitiveRenderMode", 2);
    s_cap.Set<uint8_t>("CaptureSource", 2);  // final colour
    { Params so(s_cap, "ShowOnlyActorComponents"); so.SetObj("InActor", nvg).Set("bIncludeFromChildActors", true).Call(); }
    Params gc(nvg, "K2_GetComponentsByClass");
    gc.Set("ComponentClass", FindClass("DynamicMeshComponent")).Call();
    auto* arr = (GML_TArray*)gc.Ptr("ReturnValue");
    for (int i = 0; arr && i < arr->Num; i++) {
        Params own(Object(((GUObject**)arr->Data)[i]), "SetOnlyOwnerSee");
        own.Set("bNewOnlyOwnerSee", false).Call();
    }
    Params ll(lever, "K2_GetComponentLocation"); ll.Call(); Vec at = ll.Return<Vec>();
    Params lr(lever, "K2_GetComponentRotation"); lr.Call(); Rot rr = lr.Return<Rot>();
    auto world = [&](Vec v) {
        Params p(Lib("KismetMathLibrary"), "GreaterGreater_VectorRotator");
        p.Set("A", v).Set("B", rr).Call();
        Vec r = p.Return<Vec>();
        return Vec{at.x + r.x, at.y + r.y, at.z + r.z};
    };
    Vec f = world(from), t = world({0, 0, -4});
    Params look(Lib("KismetMathLibrary"), "FindLookAtRotation");
    look.Set("Start", f).Set("Target", t).Call();
    Params mv(Object(API->GetOuter(s_cap.ptr)), "K2_SetActorLocationAndRotation");
    mv.Set("NewLocation", f).Set("NewRotation", look.Return<Rot>()).Set("bSweep", false).Set("bTeleport", true).Call();
    Params cs(s_cap, "CaptureScene"); cs.Call();
    Params ex(Lib("KismetRenderingLibrary"), "ExportRenderTarget");
    ex.SetObj("WorldContextObject", Object(API->WorldContext())).SetObj("TextureRenderTarget", s_rt).SetString("FilePath", kDir).SetString("Filename", name + L".png").Call();
    Log("SHOT goggle");
}
// The body that shows the goggle ("CombinedNonLocal" or the mannequin's "Preview"), from in front and beside.
static void Bodies(const std::wstring& tag) {
    if (!s_rt) return;
    GUClass* sk = FindClass("SkeletalMeshComponent");
    int shot = 0;
    for (int i = 0; i < API->ObjectCount(); i++) {
        GUObject* o = API->ObjectAt(i);
        if (!o || !API->IsA(o, sk) || !API->IsValid(o)) continue;
        Object c(o);
        std::string n = c.Name();
        if (n != "CombinedNonLocal" && n != "Preview") continue;
        Params kids(c, "GetChildrenComponents"); kids.Set("bIncludeAllDescendants", false).Call();
        auto* arr = (GML_TArray*)kids.Ptr("Children");
        std::vector<GUObject*> mine;
        for (int k = 0; arr && k < arr->Num; k++)
            if (GUObject* x = ((GUObject**)arr->Data)[k]; x && Object(x).Name().rfind("DynamicMesh", 0) == 0) mine.push_back(x);
        if (mine.empty()) continue;
        Params sl(c, "GetSocketLocation"); sl.Set("InSocketName", API->MakeName("head")).Call(); Vec head = sl.Return<Vec>();
        Params rv(c, "GetRightVector"); rv.Call(); Vec right = rv.Return<Vec>();
        Params fv(c, "GetForwardVector"); fv.Call(); Vec front = right; right = fv.Return<Vec>();  // body meshes face +Y
        s_cap.Set<uint8_t>("PrimitiveRenderMode", 1);  // the whole scene, so it is lit
        s_cap.SetBool("bCaptureEveryFrame", false);
        { Params oo(c, "SetOnlyOwnerSee"); oo.Set("bNewOnlyOwnerSee", false).Call(); }
        { Params no(c, "SetOwnerNoSee"); no.Set("bNewOwnerNoSee", false).Call(); }
        API->ExecConsoleCommand("r.EyeAdaptation.ExposureOffset 0");
        {  // a fixed bright exposure for this camera: a fresh capture has not adapted to the room
            Params fx(Lib("KismetSystemLibrary"), "ExecuteConsoleCommand");
            fx.SetObj("WorldContextObject", Object(API->WorldContext())).SetString("Command", L"r.DefaultFeature.AutoExposure 0").Call();
        }
        for (GUObject* x : mine) {
            Object m(x);
            Params own(m, "SetOwnerNoSee"); own.Set("bNewOwnerNoSee", false).Call();
            Params oo(m, "SetOnlyOwnerSee"); oo.Set("bNewOnlyOwnerSee", false).Call();
        }
        Vec at{head.x, head.y, head.z + 14};
        const Vec dirs[] = {{front.x * 105, front.y * 105, 6}, {right.x * 105, right.y * 105, 0}};
        for (int v = 0; v < 2; v++) {
            Vec from{at.x + dirs[v].x, at.y + dirs[v].y, at.z + dirs[v].z};
            Params look(Lib("KismetMathLibrary"), "FindLookAtRotation");
            look.Set("Start", from).Set("Target", at).Call();
            Params mv(Object(API->GetOuter(s_cap.ptr)), "K2_SetActorLocationAndRotation");
            mv.Set("NewLocation", from).Set("NewRotation", look.Return<Rot>()).Set("bSweep", false).Set("bTeleport", true).Call();
            Params cs(s_cap, "CaptureScene"); cs.Call();
            Params ex(Lib("KismetRenderingLibrary"), "ExportRenderTarget");
            std::wstring file = tag + L"_" + (n == "Preview" ? L"mannequin" : L"body") + std::to_wstring(shot) + (v ? L"_side" : L"_front") + L".png";
            ex.SetObj("WorldContextObject", Object(API->WorldContext())).SetObj("TextureRenderTarget", s_rt).SetString("FilePath", kDir).SetString("Filename", file).Call();
        }
        shot++;
    }
    Log("SHOT {} bodies", shot);
    { Params cl(s_cap, "ClearShowOnlyComponents"); cl.Call(); }
}
static void MannequinDown() {
    GUClass* sk = FindClass("SkeletalMeshComponent");
    GUClass* gmc = FindClass("BP_GearManagerComponent_C");
    Object gm;
    for (int i = 0; i < API->ObjectCount(); i++) {
        GUObject* o = API->ObjectAt(i);
        if (o && API->IsA(o, gmc) && API->IsValid(o) && Object(o).Name().rfind("Default", 0) != 0 && Object(o).GetObj("CombinedMesh_NVG")) gm = Object(o);
    }
    if (!gm) return;
    for (int i = 0; i < API->ObjectCount(); i++) {
        GUObject* o = API->ObjectAt(i);
        if (!o || !API->IsA(o, sk) || !API->IsValid(o) || Object(o).Name() != "Preview") continue;
        if (Object(o).GetObj("SkinnedAsset").ptr != gm.GetObj("CombinedMesh").ptr) continue;
        Params set(Object(o), "SetSkinnedAssetAndUpdate");
        set.SetObj("NewMesh", gm.GetObj("CombinedMesh_NVG")).Set("bReinitPose", false).Call();
        Log("mannequin forced down");
    }
}
// What a menu tile would draw for every Night Vision item that is ours or a GPNVG-18.
static void Pictures(const char* when) {
    GUClass* nv = FindClass("OutfitItem_NightVision_C");
    GUClass* tileCls = FindClass("WB_CustomizationItem_C");
    if (!nv || !tileCls) { Log("PIC no tile class"); return; }
    Params make(Lib("WidgetBlueprintLibrary"), "Create");
    make.SetObj("WorldContextObject", Object(API->WorldContext())).Set("WidgetType", tileCls).Set("OwningPlayer", (GUObject*)nullptr).Call();
    Object tile = make.Return<GUObject*>();
    if (!tile) { Log("PIC no tile"); return; }
    for (int i = 0; i < API->ObjectCount(); i++) {
        GUObject* o = API->ObjectAt(i);
        if (!o || !API->IsA(o, nv) || !API->IsValid(o) || Object(o).Name().rfind("Default", 0) == 0) continue;
        std::string name = Object(o).Name();
        if (name.find("GPNVG") == std::string::npos && name.rfind("OutfitItem_", 0) != 0) continue;
        tile.Set("OutfitItem", o);
        Params brush(tile, "GetBrush");
        brush.Call();
        GFProperty* ret = API->FindProperty((GUStruct*)API->FindFunction(tile.Struct(), "GetBrush"), "ReturnValue");
        GML_PropInfo b{}, r{};
        API->GetPropertyInfo(ret, &b);
        API->GetPropertyInfo(API->FindProperty(b.structType, "ResourceObject"), &r);
        GUObject* shown = *(GUObject**)((uint8_t*)brush.Ptr("ReturnValue") + r.offset);
        Log("PIC {}: {} shows {}", when, name, shown ? Object(shown).Name() : "nothing");
    }
}
static void Views(const std::wstring& n) {
    Capture(n + L"_front", {45, 0, -2});
    Capture(n + L"_rear", {-45, 0, -2});
}

GML_AWAKE() {
    On(GML_EVENT_TICK, [](void*) {
        static ULONGLONG t0 = GetTickCount64(), at = 0;
        static int step = 0;
        ULONGLONG now = GetTickCount64();
        if (now < at) return;
        auto wait = [&](int ms) { at = now + ms; step++; };
        auto shot = [](const char* n) { API->ExecConsoleCommand((std::string("HighResShot 1600x900 filename=C:\\chimerashots\\") + n + ".png").c_str()); };
        switch (step) {
        case 0: if (now - t0 > 20000) {
                Params p(Lib("GameplayStatics"), "OpenLevel");
                p.SetObj("WorldContextObject", Object(API->WorldContext())).Set("LevelName", API->MakeName("/Game/Maps/TeamRoom/Teamroom")).Set("bAbsolute", true).Call();
                wait(20000);
            } break;
        case 1: {
            static int sub = 0;
            if (sub == 0) { Dev("plain 0"); sub = 1; at = now + 4000; }
            else if (sub == 1) {
                Object lever = Nvg().GetObj("NVG");
                Params p(lever, "SetLeverAngle");
                p.Set("NewAngle", -lever.Get<float>("LeverLimitNegative")).Set("DualAxisForwardVector", Vec{1, 0, 0}).Set("bAllowThrowingEvents", true).Call();
                sub = 2; at = now + 3000;
            } else if (sub == 2) { shot("view_stock"); sub = 3; at = now + 1500; }
            else { Dev("wear 0"); wait(4000); }
        } break;
        case 2: Dev("state"); Pictures("worn"); Views(L"down"); Bodies(L"stowed"); wait(500); break;
        case 3: {  // flip the goggle onto the eyes and switch it on, as the lever would
            Object nvg = Nvg(), lever = nvg ? nvg.GetObj("NVG") : Object();
            if (lever) {
                float lim = lever.Get<float>("LeverLimitNegative");
                Params p(lever, "SetLeverAngle");
                p.Set("NewAngle", -lim).Set("DualAxisForwardVector", Vec{1, 0, 0}).Set("bAllowThrowingEvents", true).Call();
                Log("lever {} -> {}", lim, lever.Get<float>("CurrentLeverAngle"));
            }
            wait(3000); } break;
        case 4: {
            Dev("state"); Bodies(L"lowered");
            Object lever = Nvg().GetObj("NVG");
            Params cm(Lib("GameplayStatics"), "GetPlayerCameraManager");
            cm.SetObj("WorldContextObject", Object(API->WorldContext())).Set("PlayerIndex", (int32_t)0).Call();
            Object cam = cm.Return<GUObject*>();
            Params cl(cam, "GetCameraLocation"); cl.Call(); Vec e = cl.Return<Vec>();
            Params ll(lever, "K2_GetComponentLocation"); ll.Call(); Vec o = ll.Return<Vec>();
            Params lr(lever, "K2_GetComponentRotation"); lr.Call(); Rot r = lr.Return<Rot>();
            Params p(Lib("KismetMathLibrary"), "LessLess_VectorRotator");
            p.Set("A", Vec{e.x - o.x, e.y - o.y, e.z - o.z}).Set("B", r).Call();
            Vec v = p.Return<Vec>();
            Log("EYE in lever space ({:.3f}, {:.3f}, {:.3f}) angle {:.1f}", v.x, v.y, v.z, lever.Get<float>("CurrentLeverAngle"));
            shot("view_both"); wait(1500); } break;
        case 5: Dev("pod 1 1"); wait(1500); break;
        case 6: shot("view_right_up"); Bodies(L"rightup"); wait(1500); break;
        case 7: Dev("pod 0 0"); Dev("pod 1 0"); MannequinDown(); wait(2000); break;
        case 8: Bodies(L"down"); Dev("pod 1 1"); wait(1500); break;
        // A fake left hand (side 0) takes its pod and swings it back down, then lets go.
        case 9: Bodies(L"downup"); Dev("pod 0 1"); wait(1500); break;
        case 10: Dev("hand 0 1 -1.8 -6.55 9"); wait(300); break;
        case 11: Dev("state"); Dev("hand 0 1 1.0 -8.0 -4.4"); wait(300); break;
        case 12: Dev("hand 0 0 1.0 -8.0 -4.4"); wait(1200); break;
        case 13: Dev("state"); Dev("hand 0 -1 0 0 0"); shot("view_left_down"); Views(L"leftdown"); wait(1500); break;
        // Back to the plain goggle: its model returns to the body and ours leaves it.
        case 14: Dev("plain 0"); wait(2500); break;
        case 15: {
            Dev("state"); Pictures("plain");
            Object da = LoadObject("/Game/Characters/Data/DA_NightVision_GPNVG18_Green.DA_NightVision_GPNVG18_Green");
            Log("PLAIN mesh {} enabled {}", da.GetObj("Mesh") ? da.GetObj("Mesh").Name() : "MISSING", da.GetObj("EnabledMesh") ? da.GetObj("EnabledMesh").Name() : "MISSING");
            wait(500); } break;
        // Map changes with the goggle on: the plugin must drop it and fit the new pawn's.
        case 16: case 18: case 20: Dev("wear 0"); wait(5000); break;
        case 17: case 19: case 21: {
            Dev("state");
            Log("TRAVEL {} with the goggle on", (step - 15) / 2);
            Params p(Lib("GameplayStatics"), "OpenLevel");
            p.SetObj("WorldContextObject", Object(API->WorldContext())).Set("LevelName", API->MakeName("/Game/Maps/TeamRoom/Teamroom")).Set("bAbsolute", true).Call();
            wait(22000);
        } break;
        case 22: Dev("state"); Log("DEV TEST COMPLETE"); step++; break;
        }
    });
    return 0;
}
