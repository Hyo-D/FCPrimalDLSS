// DLAA collects more detail than one frame has, so textures may use a slightly larger mip level
// than the game picks. Its material samplers are swapped for copies with a negative mip bias.
#include "common.h"
#include <unordered_map>

namespace
{
    struct Copy { ComPtr<ID3D11SamplerState> original, sharper; };  // the reference keeps the address from being used again
    auto& copies = *new std::unordered_map<ID3D11SamplerState*, Copy>;

    // Materials repeat their textures or use anisotropic filtering. Shadows compare, effects clamp.
    bool is_material(const D3D11_SAMPLER_DESC& d)
    {
        if (d.MaxLOD <= 0) return false;
        return d.Filter == D3D11_FILTER_ANISOTROPIC || (d.Filter == D3D11_FILTER_MIN_MAG_MIP_LINEAR && d.AddressU == D3D11_TEXTURE_ADDRESS_WRAP);
    }

    ID3D11SamplerState* sharper(ID3D11SamplerState* sampler)
    {
        const auto [entry, is_new] = copies.try_emplace(sampler);
        Copy& copy = entry->second;
        if (is_new)
        {
            copy.original = sampler;
            D3D11_SAMPLER_DESC d;
            sampler->GetDesc(&d);
            if (is_material(d))
            {
                d.MipLODBias += settings().texture_bias + dlaa_texture_bias();
                ComPtr<ID3D11Device> device;
                sampler->GetDevice(&device);
                if (SUCCEEDED(device->CreateSamplerState(&d, &copy.sharper))) log_line("texture sampler with filter %d gets bias %.2f", d.Filter, d.MipLODBias);
            }
        }
        return copy.sharper ? copy.sharper.Get() : sampler;
    }
}

void textures_bias_changed() { copies.clear(); }

bool textures_replace(UINT count, ID3D11SamplerState* const* samplers, ID3D11SamplerState** replaced)
{
    if (settings().texture_bias + dlaa_texture_bias() == 0) return false;
    for (UINT i = 0; i < count; ++i) replaced[i] = samplers[i] ? sharper(samplers[i]) : nullptr;
    return true;
}
