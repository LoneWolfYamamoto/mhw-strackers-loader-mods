// lwy_menu_draw.cpp - draws the menu, the notices and what the mods want to show into the game's picture just before it is shown.
//
// The game has one swap chain for its whole life (exe+0x51C7050 -> the renderer, +0x1488 with DirectX 11, +0x1470 with 12). That object gets
// a private copy of its method table with Present and ResizeBuffers replaced; no code and no table of another DLL is changed. The game calls
// Present in its main thread. Nothing of the swap chain is kept from one frame to the next, so the game can change its size at any time.
//
// The copy lies in this DLL's own data on purpose: other mods look up which DLL a method table belongs to. It is longer than the documented
// table, because Windows' own swap chain has more entries, and it starts a little earlier (type information).
#include "lwy_menu_parts.h"

#include <d3d11.h>
#include <d3d12.h>
#include <d3dcompiler.h>
#include <dxgi1_4.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <new>

#include "imgui.h"
#include "backends/imgui_impl_dx11.h"
#include "backends/imgui_impl_dx12.h"

// Used by ImGui's DirectX files. They are looked up when the menu is opened for the first time, so no DLL needs them just to be loaded.
HRESULT WINAPI D3DCompile(const void* data, SIZE_T size, const char* file, const D3D_SHADER_MACRO* defines, ID3DInclude* include, const char* entry,
                          const char* target, UINT flags, UINT flags2, ID3DBlob** code, ID3DBlob** errors) {
    const HMODULE dll = LoadLibraryExW(L"d3dcompiler_47.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);       // stays loaded
    const auto real = reinterpret_cast<pD3DCompile>(reinterpret_cast<void*>(dll ? GetProcAddress(dll, "D3DCompile") : nullptr));
    return real ? real(data, size, file, defines, include, entry, target, flags, flags2, code, errors) : E_NOTIMPL;
}
HRESULT WINAPI CreateDXGIFactory1(REFIID id, void** factory) {
    const HMODULE dll = GetModuleHandleW(L"dxgi.dll");      // the one the game uses
    const auto real = reinterpret_cast<HRESULT(WINAPI*)(REFIID, void**)>(reinterpret_cast<void*>(dll ? GetProcAddress(dll, "CreateDXGIFactory1") : nullptr));
    return real ? real(id, factory) : E_NOTIMPL;
}

// The library's own versions would bring the whole machinery for C++ exceptions into every DLL.
void* operator new(std::size_t n) {
    void* p = std::malloc(n ? n : 1);
    if (!p) lwy::menu::ImGuiFailed("memory", 0);
    return p;
}
void* operator new[](std::size_t n) { return operator new(n); }
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }

namespace lwy::menu {
namespace {

constexpr std::uint64_t kRenderer = 0x51C7050, kIsDx12 = 0x51CC080;
constexpr std::uint64_t kQueue12 = 0x20, kChain12 = 0x1470, kChain11 = 0x1488, kChains = 0x14A0;

// ---------- the private method table ----------
constexpr int kFront = 8, kBack = 256;
constexpr int kPresent = 8, kResize = 13, kPresent1 = 22, kResize1 = 39;
std::uint64_t gTable[kFront + kBack], gOriginal[kResize1 + 1], gGamesTable;
std::uint64_t gChain;                            // the swap chain that has our table
bool gDx12, gInside;
DWORD gThread;
int gPutBack;

using PresentFn = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT);
using Present1Fn = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain1*, UINT, UINT, const DXGI_PRESENT_PARAMETERS*);
using ResizeFn = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT, UINT, DXGI_FORMAT, UINT);
using Resize1Fn = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain3*, UINT, UINT, UINT, DXGI_FORMAT, UINT, const UINT*, IUnknown* const*);

void DrawInto(IDXGISwapChain* chain);
void LetGo();
void WaitBeforeResize();

// true: this call draws, and calls that come back into the table until it is over do not
bool Enter(IDXGISwapChain* chain, UINT flags) {
    if (gInside || (flags & DXGI_PRESENT_TEST) || !AnythingToShow() || GetCurrentThreadId() != gThread) return false;
    gInside = true;
    static IDXGISwapChain* to;
    to = chain;
    Guarded([] { DrawInto(to); });
    LetGo();
    return true;
}

HRESULT STDMETHODCALLTYPE OnPresent(IDXGISwapChain* chain, UINT interval, UINT flags) {
    const bool entered = Enter(chain, flags);
    const HRESULT r = reinterpret_cast<PresentFn>(gOriginal[kPresent])(chain, interval, flags);
    if (entered) gInside = false;
    return r;
}
HRESULT STDMETHODCALLTYPE OnPresent1(IDXGISwapChain1* chain, UINT interval, UINT flags, const DXGI_PRESENT_PARAMETERS* p) {
    const bool entered = Enter(chain, flags);
    const HRESULT r = reinterpret_cast<Present1Fn>(gOriginal[kPresent1])(chain, interval, flags, p);
    if (entered) gInside = false;
    return r;
}
HRESULT STDMETHODCALLTYPE OnResize(IDXGISwapChain* chain, UINT count, UINT w, UINT h, DXGI_FORMAT format, UINT flags) {
    WaitBeforeResize();
    return reinterpret_cast<ResizeFn>(gOriginal[kResize])(chain, count, w, h, format, flags);
}
HRESULT STDMETHODCALLTYPE OnResize1(IDXGISwapChain3* chain, UINT count, UINT w, UINT h, DXGI_FORMAT format, UINT flags, const UINT* mask, IUnknown* const* queues) {
    WaitBeforeResize();
    return reinterpret_cast<Resize1Fn>(gOriginal[kResize1])(chain, count, w, h, format, flags, mask, queues);
}

void Replace(int entry, void* with) {
    gOriginal[entry] = gTable[kFront + entry];
    gTable[kFront + entry] = reinterpret_cast<std::uint64_t>(with);
}

// The methods of a newer interface are only there when asking for it gives the same object.
template <class T> bool Same(IDXGISwapChain* chain) {
    T* newer = nullptr;
    if (FAILED(chain->QueryInterface(IID_PPV_ARGS(&newer))) || !newer) return false;
    const bool same = static_cast<void*>(newer) == chain;
    newer->Release();
    return same;
}

bool Exchange(std::uint64_t from, std::uint64_t to) {
    return InterlockedCompareExchange64(reinterpret_cast<volatile LONG64*>(gChain), static_cast<LONG64>(to), static_cast<LONG64>(from)) == static_cast<LONG64>(from);
}
std::uint64_t OurTable() { return reinterpret_cast<std::uint64_t>(gTable + kFront); }

// ---------- DirectX 11 and 12 ----------
ID3D11Device* gDevice11;
ID3D11DeviceContext* gContext11;

constexpr UINT kMostFrames = 8, kTextures = 64;
ID3D12Device* gDevice12;
ID3D12CommandQueue *gQueue, *gUploads;           // the game's, and one of our own for ImGui's textures: that one can never be kept waiting by the game
ID3D12DescriptorHeap *gTargetHeap, *gTextureHeap;
ID3D12CommandAllocator* gAllocators[kMostFrames];
ID3D12GraphicsCommandList* gList;
ID3D12Fence* gFence;
HANDLE gFenceEvent;
UINT64 gSent, gSentIn[kMostFrames];              // the last number sent to the fence, and the one of each frame
UINT gFrames, gFrame;                            // like ImGui's own buffers, gFrame only moves on with a frame that is drawn
bool gTextureUsed[kTextures];

DXGI_FORMAT gFormat = DXGI_FORMAT_UNKNOWN;       // the one the renderer was started for; UNKNOWN = not started
int gFailures;                                   // frames in a row that could not be drawn
bool gFailedOpen;                                // ... with the menu open
double gFailedSince;

// Every wait has an end. false: the graphics card is not done yet
bool WaitFor(UINT64 number, DWORD milliseconds) {
    const double end = Seconds() + milliseconds / 1000.0;
    while (gFence->GetCompletedValue() < number) {
        const double left = end - Seconds();
        if (left <= 0) return false;
        if (SUCCEEDED(gFence->SetEventOnCompletion(number, gFenceEvent))) WaitForSingleObject(gFenceEvent, static_cast<DWORD>(std::min(left * 1000 + 1, 20.0)));
        else Sleep(1);
    }
    return true;
}

// While the menu is closed the game must not be held up by a notice or by what a mod draws: then the frame is left out sooner.
DWORD Patience() { return MenuOpen() ? 500 : 30; }

void WaitBeforeResize() {
    if (gFence && !WaitFor(gSent, 2000)) Log("menu: the picture changes its size, but the graphics card has not finished the menu yet");
}

// What one frame holds of the game's things. It lies here and not in the functions that draw, because it must also be let go when drawing
// breaks off in the middle: with one reference left the game cannot change its picture's size any more, and then it ends itself.
struct Held {
    IUnknown* back;                              // the picture
    ID3D11RenderTargetView* target;              // DirectX 11 only, like everything below
    bool state;                                  // the rest was read: what ImGui does not put back itself
    ID3D11RenderTargetView* targets[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT];
    ID3D11DepthStencilView* depth;
    ID3D11HullShader* hull;
    ID3D11DomainShader* domain;
    ID3D11ComputeShader* compute;
} gHeld;

void LetGo() {
    Held& h = gHeld;
    if (h.state) {
        gContext11->OMSetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, h.targets, h.depth);
        gContext11->HSSetShader(h.hull, nullptr, 0);
        gContext11->DSSetShader(h.domain, nullptr, 0);
        gContext11->CSSetShader(h.compute, nullptr, 0);
    }
    for (IUnknown* used : std::initializer_list<IUnknown*>{h.back, h.target, h.depth, h.hull, h.domain, h.compute}) if (used) used->Release();
    for (ID3D11RenderTargetView* t : h.targets) if (t) t->Release();
    h = {};
}

// A frame that cannot be drawn is left out. After three in a row the menu gives up; while it is closed only when that goes on for 3 seconds.
void Skip(const char* why, HRESULT r = S_OK) {
    if (gFailedOpen != MenuOpen()) gFailures = 0;
    gFailedOpen = MenuOpen();
    if (!gFailures++) gFailedSince = Seconds();
    if (gFailures < 3 || (!gFailedOpen && Seconds() - gFailedSince < 3)) return;
    char line[160];
    std::snprintf(line, sizeof line, "%s (0x%08lX)", why, static_cast<unsigned long>(r));
    Broken(line);
}

bool Start11() {
    gDevice11->GetImmediateContext(&gContext11);
    return gContext11 && ImGui_ImplDX11_Init(gDevice11, gContext11) && ImGui_ImplDX11_CreateDeviceObjects();
}

bool Make12() {
    D3D12_DESCRIPTOR_HEAP_DESC h{D3D12_DESCRIPTOR_HEAP_TYPE_RTV, 1, D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0};
    if (FAILED(gDevice12->CreateDescriptorHeap(&h, IID_PPV_ARGS(&gTargetHeap)))) return false;
    h = {D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, kTextures, D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0};
    if (FAILED(gDevice12->CreateDescriptorHeap(&h, IID_PPV_ARGS(&gTextureHeap)))) return false;
    const D3D12_COMMAND_QUEUE_DESC q{};
    if (FAILED(gDevice12->CreateCommandQueue(&q, IID_PPV_ARGS(&gUploads)))) return false;
    for (UINT i = 0; i < gFrames; ++i)
        if (FAILED(gDevice12->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&gAllocators[i])))) return false;
    if (FAILED(gDevice12->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, gAllocators[0], nullptr, IID_PPV_ARGS(&gList))) || FAILED(gList->Close())) return false;
    gFenceEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    return gFenceEvent && SUCCEEDED(gDevice12->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&gFence)));
}

bool Start12(DXGI_FORMAT format, UINT buffers) {
    if (!gFence) {
        gFrames = buffers < 2 ? 2 : buffers > kMostFrames ? kMostFrames : buffers;
        if (!Make12()) return false;
    }
    ImGui_ImplDX12_InitInfo i;
    i.Device = gDevice12;
    i.CommandQueue = gUploads;
    i.NumFramesInFlight = static_cast<int>(gFrames);
    i.RTVFormat = format;
    i.SrvDescriptorHeap = gTextureHeap;
    i.SrvDescriptorAllocFn = [](ImGui_ImplDX12_InitInfo* info, D3D12_CPU_DESCRIPTOR_HANDLE* cpu, D3D12_GPU_DESCRIPTOR_HANDLE* gpu) {
        UINT n = 0;
        while (n < kTextures - 1 && gTextureUsed[n]) ++n;
        gTextureUsed[n] = true;
        const UINT size = info->Device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        *cpu = gTextureHeap->GetCPUDescriptorHandleForHeapStart();
        *gpu = gTextureHeap->GetGPUDescriptorHandleForHeapStart();
        cpu->ptr += n * size;
        gpu->ptr += n * size;
    };
    i.SrvDescriptorFreeFn = [](ImGui_ImplDX12_InitInfo* info, D3D12_CPU_DESCRIPTOR_HANDLE cpu, D3D12_GPU_DESCRIPTOR_HANDLE) {
        const auto n = (cpu.ptr - gTextureHeap->GetCPUDescriptorHandleForHeapStart().ptr) / info->Device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        if (n < kTextures) gTextureUsed[n] = false;
    };
    return ImGui_ImplDX12_Init(&i) && ImGui_ImplDX12_CreateDeviceObjects();
}

// With HDR the picture holds brightness in the way of HDR10 (BT.2020, PQ): plain colors would be as bright as the screen can get.
// White becomes 200 cd/m2, the brightness of white paper on an HDR screen.
// The two curves stand in tables, because a mod can draw many thousand points with different colors.
constexpr int kCurve = 4096;
float gLinear[256];                              // from a color value to the brightness 0..1
ImU8 gCurve[kCurve + 1];                         // from the fourth root of the brightness to the value in the picture

void MakeCurves() {
    for (int i = 0; i < 256; ++i) {
        const float v = static_cast<float>(i) / 255.0f;
        gLinear[i] = v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f);
    }
    for (int i = 0; i <= kCurve; ++i) {
        const float p = std::pow(std::pow(static_cast<float>(i) / kCurve, 4.0f) * (200.0f / 10000.0f), 0.1593017578f);
        const float v = std::pow((0.8359375f + 18.8515625f * p) / (1.0f + 18.6875f * p), 78.84375f);
        gCurve[i] = static_cast<ImU8>(v * 255.0f + 0.5f);
    }
}

ImU32 ForHdr(ImU32 color) {
    const float r = gLinear[color & 0xFF], g = gLinear[color >> 8 & 0xFF], b = gLinear[color >> 16 & 0xFF];
    const auto value = [](float bright) -> ImU32 { return gCurve[static_cast<int>(std::sqrt(std::sqrt(std::min(bright, 1.0f))) * kCurve + 0.5f)]; };
    return value(0.6274f * r + 0.3293f * g + 0.0433f * b) | value(0.0691f * r + 0.9195f * g + 0.0114f * b) << 8 |
           value(0.0164f * r + 0.0880f * g + 0.8956f * b) << 16 | (color & 0xFF000000u);
}
static_assert(IM_COL32_R_SHIFT == 0 && IM_COL32_B_SHIFT == 16 && IM_COL32_A_SHIFT == 24);

void ColorsForHdr(ImDrawData* data) {
    if (gLinear[255] == 0) MakeCurves();
    ImU32 last = 0, result = ForHdr(0);
    for (ImDrawList* list : data->CmdLists)
        for (ImDrawVert& v : list->VtxBuffer) {
            if (v.col != last) { last = v.col; result = ForHdr(last); }
            v.col = result;
        }
}

ImDrawData* Frame(UINT64 w, UINT h) {
    BuildFrame(static_cast<float>(w), static_cast<float>(h));
    ImDrawData* data = ImGui::GetDrawData();
    if (gFormat == DXGI_FORMAT_R10G10B10A2_UNORM) ColorsForHdr(data);
    return data;
}

void Done() {
    gFailures = 0;
    FrameDrawn();
}

void Draw11(IDXGISwapChain* chain) {
    ID3D11Texture2D* back = nullptr;
    HRESULT r = chain->GetBuffer(0, IID_PPV_ARGS(&back));
    if (FAILED(r)) return Skip("the game's picture was refused", r);
    Held& h = gHeld;
    h.back = back;
    D3D11_TEXTURE2D_DESC d;
    back->GetDesc(&d);
    r = gDevice11->CreateRenderTargetView(back, nullptr, &h.target);
    if (FAILED(r)) return Skip("the game's picture cannot be drawn into", r);

    ImDrawData* data = Frame(d.Width, d.Height);
    if (!data->TotalVtxCount) return Done();     // a mod may draw, but has nothing to draw now
    gContext11->OMGetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, h.targets, &h.depth);
    gContext11->HSGetShader(&h.hull, nullptr, nullptr);
    gContext11->DSGetShader(&h.domain, nullptr, nullptr);
    gContext11->CSGetShader(&h.compute, nullptr, nullptr);
    h.state = true;
    gContext11->OMSetRenderTargets(1, &h.target, nullptr);
    ImGui_ImplDX11_RenderDrawData(data);
    r = gDevice11->GetDeviceRemovedReason();
    if (FAILED(r)) return Skip("the graphics card was reset", r);
    Done();
}

void Draw12(IDXGISwapChain* chain) {
    if (!WaitFor(gSentIn[gFrame], Patience())) return Skip("the graphics card does not finish");
    HRESULT r = gDevice12->GetDeviceRemovedReason();
    if (FAILED(r)) return Skip("the graphics card was reset", r);
    IDXGISwapChain3* chain3 = nullptr;
    ID3D12Resource* back = nullptr;
    r = chain->QueryInterface(IID_PPV_ARGS(&chain3));
    if (SUCCEEDED(r)) {
        r = chain3->GetBuffer(chain3->GetCurrentBackBufferIndex(), IID_PPV_ARGS(&back));
        chain3->Release();
    }
    if (FAILED(r)) return Skip("the game's picture was refused", r);
    gHeld.back = back;                           // the card's work is waited for before a change of size (OnResize)
    const D3D12_RESOURCE_DESC d = back->GetDesc();
    const D3D12_CPU_DESCRIPTOR_HANDLE target = gTargetHeap->GetCPUDescriptorHandleForHeapStart();
    gDevice12->CreateRenderTargetView(back, nullptr, target);

    ImDrawData* data = Frame(d.Width, d.Height);
    if (!data->TotalVtxCount) return Done();
    bool done = true;
    for (const ImTextureData* t : *data->Textures) done &= t->Status == ImTextureStatus_OK;
    if (!done && !WaitFor(gSent, Patience())) return Skip("the graphics card does not finish");       // new letters: earlier frames may still be using the texture
    const UINT used = gFrame;
    r = gAllocators[used]->Reset();
    if (SUCCEEDED(r)) r = gList->Reset(gAllocators[used], nullptr);
    if (SUCCEEDED(r)) {
        D3D12_RESOURCE_BARRIER b{};
        b.Transition = {back, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_RENDER_TARGET};
        gList->ResourceBarrier(1, &b);
        gList->OMSetRenderTargets(1, &target, FALSE, nullptr);
        gList->SetDescriptorHeaps(1, &gTextureHeap);
        ImGui_ImplDX12_RenderDrawData(data, gList);
        gFrame = (used + 1) % gFrames;
        b.Transition = {back, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PRESENT};
        gList->ResourceBarrier(1, &b);
        r = gList->Close();
    }
    if (SUCCEEDED(r)) {
        ID3D12CommandList* const lists[] = {gList};
        gQueue->ExecuteCommandLists(1, lists);
        r = gQueue->Signal(gFence, ++gSent);
        gSentIn[used] = gSent;
    }
    if (FAILED(r)) return Skip("the graphics card refused the menu", r);
    Done();
}

void DrawInto(IDXGISwapChain* chain) {
    DXGI_SWAP_CHAIN_DESC d;
    if (FAILED(chain->GetDesc(&d)) || !d.BufferDesc.Width || !d.BufferDesc.Height) return;
    if (gFormat != DXGI_FORMAT_UNKNOWN && gFormat != d.BufferDesc.Format) {     // HDR was switched on or off
        if (gDx12) {
            if (!WaitFor(gSent, Patience())) return Skip("the graphics card does not finish");
            ImGui_ImplDX12_Shutdown();
            gFormat = DXGI_FORMAT_UNKNOWN;
        } else gFormat = d.BufferDesc.Format;
    }
    if (gFormat == DXGI_FORMAT_UNKNOWN) {
        if (!ImGui::GetCurrentContext()) StartPages();
        if (!(gDx12 ? Start12(d.BufferDesc.Format, d.BufferCount) : Start11())) return Broken("DirectX could not be prepared for the menu");
        gFormat = d.BufferDesc.Format;
        Log("menu: drawing with DirectX %d, picture %ux%u, format %d", gDx12 ? 12 : 11, d.BufferDesc.Width, d.BufferDesc.Height, static_cast<int>(gFormat));
    }
    if (gDx12) Draw12(chain); else Draw11(chain);
}

}  // namespace

Drawing PrepareDrawing() {
    const std::uint64_t renderer = Ptr(Exe() + kRenderer);
    std::uint32_t chains = 0;
    std::uint8_t dx12 = 0;                       // only means something once there is a renderer
    if (!renderer || !Read(renderer + kChains, chains) || chains != 1 || !Read(Exe() + kIsDx12, dx12)) return Drawing::NotYet;
    const std::uint64_t chain = Ptr(renderer + (dx12 ? kChain12 : kChain11));
    if (!chain) return Drawing::NotYet;
    if (gChain) {
        if (chain == gChain) return Drawing::Ready;
        Log("menu: the game made a new swap chain");         // it never does
        return Drawing::Never;
    }

    std::uint64_t entries[kResize + 1];
    gGamesTable = Ptr(chain);
    if (!gGamesTable || !Read(gGamesTable, entries, sizeof entries)) return Drawing::Never;
    for (std::uint64_t e : entries) if (!e) return Drawing::Never;
    auto* object = reinterpret_cast<IDXGISwapChain*>(chain);
    gDx12 = dx12 != 0;
    if (gDx12) {
        gQueue = reinterpret_cast<ID3D12CommandQueue*>(Ptr(renderer + kQueue12));
        if (!gQueue || FAILED(object->GetDevice(IID_PPV_ARGS(&gDevice12)))) gDevice12 = nullptr;
    } else if (FAILED(object->GetDevice(IID_PPV_ARGS(&gDevice11)))) gDevice11 = nullptr;
    if (!gDevice11 && !gDevice12) {
        Log("menu: the game says DirectX %d, but its swap chain does not", gDx12 ? 12 : 11);
        return Drawing::Never;
    }
    for (int i = 0; i < kFront + kBack; ++i) if (!Read(gGamesTable + 8 * static_cast<std::uint64_t>(i) - 8 * kFront, gTable[i])) gTable[i] = 0;
    Replace(kPresent, reinterpret_cast<void*>(&OnPresent));
    Replace(kResize, reinterpret_cast<void*>(&OnResize));
    if (Same<IDXGISwapChain1>(object)) Replace(kPresent1, reinterpret_cast<void*>(&OnPresent1));
    if (Same<IDXGISwapChain3>(object)) Replace(kResize1, reinterpret_cast<void*>(&OnResize1));
    gThread = GetCurrentThreadId();
    gChain = chain;
    if (Exchange(gGamesTable, OurTable())) return Drawing::Ready;
    gChain = 0;
    return Drawing::Never;
}

bool PutTableBack() {
    std::uint64_t now;
    return gChain && Read(gChain, now) && now == gGamesTable && ++gPutBack <= 3 && Exchange(gGamesTable, OurTable());
}

// what the places above and the two switches in lwy_menu.cpp rest on
bool CodeAsExpected() {
    struct { std::uint64_t place; std::uint8_t bytes[8]; } const code[] = {
        {0x24E9630, {0x0F, 0xB6, 0x05, 0x49, 0x2A, 0xCE, 0x02, 0xC3}},      // reads exe+0x51CC080: DirectX 12?
        {0x22E58E0, {0x0F, 0xB6, 0x81, 0xD9, 0x2C, 0x00, 0x00, 0xC3}},      // reads +0x2CD9: Steam's overlay is open
        {0x22E8AA0, {0x45, 0x38, 0xB0, 0xD8, 0x2C, 0x00, 0x00, 0x0F}}};     // reads +0x2CD8: the window is being moved
    for (const auto& c : code) {
        std::uint8_t now[8];
        if (!Read(Exe() + c.place, now) || std::memcmp(now, c.bytes, 8) != 0) return false;
    }
    return true;
}

}  // namespace lwy::menu
