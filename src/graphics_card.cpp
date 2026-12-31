#include "graphics_card.h"
#include <cstdlib>
#include <cstring>

static char name_[128];
static int most_ = -1;

const char* graphics_card_name() { return name_; }
int graphics_card_most_generated() { return most_; }

int graphics_card_most_generated(UINT vendor, const char* name)
{
    if (vendor != 0x10de) return 0;               // not NVIDIA
    if (!strstr(name, "GeForce")) return -1;      // cards for workstations have names of many kinds
    const char* rtx = strstr(name, "RTX ");
    if (!rtx) return 0;                           // GTX, MX
    const int number = atoi(rtx + 4);             // 4070 -> series 40
    if (number < 2000 || number > 9999) return -1;
    const int series = number / 100;
    return series < 40 ? 0 : series < 50 ? 1 : series < 60 ? 5 : -1;
}

void graphics_card_detect(IDXGISwapChain* swap_chain)
{
    static bool done = false;
    if (done) return;
    done = true;
    ComPtr<IDXGIDevice> device;
    ComPtr<IDXGIAdapter> card;
    DXGI_ADAPTER_DESC d = {};
    if (FAILED(swap_chain->GetDevice(IID_PPV_ARGS(&device))) || FAILED(device->GetAdapter(&card)) || FAILED(card->GetDesc(&d))) return;
    WideCharToMultiByte(CP_UTF8, 0, d.Description, -1, name_, sizeof name_ - 1, nullptr, nullptr);
    if (GetEnvironmentVariableA("PRIMAL_DLAA_TEST_CARD", name_, sizeof name_)) d.VendorId = strstr(name_, "NVIDIA") ? 0x10de : 0x1002;  // for the test
    most_ = graphics_card_most_generated(d.VendorId, name_);
    if (most_ < 0) log_line("graphics card: %s, frame generation is not known yet", name_);
    else if (!most_) log_line("graphics card: %s, no frame generation", name_);
    else log_line("graphics card: %s, frame generation up to %dx", name_, most_ + 1);
}
