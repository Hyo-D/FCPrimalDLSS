// Only for the test: PRIMAL_DLAA_TEST_PICTURES=<top row> saves a part of 60 pictures in a row, exactly as Streamline
// hands them over to the screen, generated ones included.
#include "../src/common.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include <d3d12.h>
#include <dxgi1_4.h>

void test_save_shown_picture(IDXGISwapChain* swap_chain)
{
    static const bool wanted = GetEnvironmentVariableA("PRIMAL_DLAA_TEST_PICTURES", nullptr, 0) != 0;
    static const UINT TOP = [] { char text[8] = ""; GetEnvironmentVariableA("PRIMAL_DLAA_TEST_PICTURES", text, 8); return (UINT)atoi(text); }();
    static int count = 0;
    constexpr int FIRST = 500, PICTURES = 60;
    constexpr UINT WIDTH = 480, HEIGHT = 320, ROW = (WIDTH * 4 + 255) & ~255u;
    if (!wanted || ++count < FIRST || count >= FIRST + PICTURES) return;

    static ComPtr<ID3D12Device> device; static ComPtr<ID3D12CommandQueue> queue; static ComPtr<ID3D12CommandAllocator> memory;
    static ComPtr<ID3D12GraphicsCommandList> commands; static ComPtr<ID3D12Resource> buffer; static ComPtr<ID3D12Fence> fence;
    static std::vector<BYTE> all;
    ComPtr<IDXGISwapChain3> chain; ComPtr<ID3D12Resource> picture;
    if (FAILED(swap_chain->QueryInterface(IID_PPV_ARGS(&chain))) || FAILED(chain->GetBuffer(chain->GetCurrentBackBufferIndex(), IID_PPV_ARGS(&picture)))) return;
    if (!device)
    {
        picture->GetDevice(IID_PPV_ARGS(&device));
        const D3D12_COMMAND_QUEUE_DESC q = {};
        device->CreateCommandQueue(&q, IID_PPV_ARGS(&queue));
        device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&memory));
        device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, memory.Get(), nullptr, IID_PPV_ARGS(&commands));
        commands->Close();
        const D3D12_HEAP_PROPERTIES heap = { D3D12_HEAP_TYPE_READBACK };
        const D3D12_RESOURCE_DESC d = { D3D12_RESOURCE_DIMENSION_BUFFER, 0, ROW * HEIGHT, 1, 1, 1, DXGI_FORMAT_UNKNOWN, { 1, 0 }, D3D12_TEXTURE_LAYOUT_ROW_MAJOR };
        device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &d, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&buffer));
        device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence));
    }
    if (!buffer || !fence) return;
    Sleep(12);  // let the graphics card finish the picture
    memory->Reset();
    commands->Reset(memory.Get(), nullptr);
    D3D12_TEXTURE_COPY_LOCATION from = { picture.Get(), D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX }, to = { buffer.Get(), D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT };
    to.PlacedFootprint = { 0, { DXGI_FORMAT_R8G8B8A8_UNORM, WIDTH, HEIGHT, 1, ROW } };
    const D3D12_BOX box = { 0, TOP, 0, WIDTH, TOP + HEIGHT, 1 };
    commands->CopyTextureRegion(&to, 0, 0, 0, &from, &box);
    commands->Close();
    ID3D12CommandList* lists[] = { commands.Get() };
    queue->ExecuteCommandLists(1, lists);
    queue->Signal(fence.Get(), count);
    while (fence->GetCompletedValue() < (UINT64)count) Sleep(1);

    BYTE* pixels = nullptr;
    if (FAILED(buffer->Map(0, nullptr, (void**)&pixels))) return;
    for (UINT y = 0; y < HEIGHT; ++y) all.insert(all.end(), pixels + y * ROW, pixels + y * ROW + WIDTH * 4);
    buffer->Unmap(0, nullptr);
    if (count != FIRST + PICTURES - 1) return;
    FILE* f = nullptr;
    if (!fopen_s(&f, "shown.bin", "wb") && f) { fwrite(all.data(), 1, all.size(), f); fclose(f); }
}
