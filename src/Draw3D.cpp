#include "Draw3D.h"

#include <d3d11.h>

#include <cstring>
#include <vector>

namespace
{
	constexpr UINT kBox = 600;        // the square measured in the middle of the screen, in pixels
	constexpr int  kLogged = 12;      // how many measurements go to the log in a session

	int logged = 0;

	struct Target
	{
		ID3D11Texture2D*     texture = nullptr;
		D3D11_TEXTURE2D_DESC desc{};

		explicit Target(ID3D11RenderTargetView* a_view)
		{
			if (!a_view) {
				return;
			}
			ID3D11Resource* resource = nullptr;
			a_view->GetResource(&resource);
			if (resource) {
				resource->QueryInterface(__uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&texture));
				resource->Release();
			}
			if (texture) {
				texture->GetDesc(&desc);
			}
		}
		~Target()
		{
			if (texture) {
				texture->Release();
			}
		}
		Target(const Target&) = delete;
		Target& operator=(const Target&) = delete;
	};

	// The bytes of the square in the middle of a target, or nothing if it can't be read back.
	std::vector<std::uint8_t> Read(ID3D11Device* a_device, ID3D11DeviceContext* a_context, const Target& a_target)
	{
		std::vector<std::uint8_t> bytes;
		if (!a_target.texture || a_target.desc.SampleDesc.Count != 1) {
			return bytes;
		}
		const UINT width = std::min(kBox, a_target.desc.Width);
		const UINT height = std::min(kBox, a_target.desc.Height);

		D3D11_TEXTURE2D_DESC desc{};
		desc.Width = width;
		desc.Height = height;
		desc.MipLevels = 1;
		desc.ArraySize = 1;
		desc.Format = a_target.desc.Format;
		desc.SampleDesc.Count = 1;
		desc.Usage = D3D11_USAGE_STAGING;
		desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
		ID3D11Texture2D* copy = nullptr;
		if (FAILED(a_device->CreateTexture2D(&desc, nullptr, &copy))) {
			return bytes;
		}

		D3D11_BOX box{};
		box.left = (a_target.desc.Width - width) / 2;
		box.top = (a_target.desc.Height - height) / 2;
		box.right = box.left + width;
		box.bottom = box.top + height;
		box.back = 1;
		a_context->CopySubresourceRegion(copy, 0, 0, 0, 0, a_target.texture, 0, &box);

		D3D11_MAPPED_SUBRESOURCE map{};
		if (SUCCEEDED(a_context->Map(copy, 0, D3D11_MAP_READ, 0, &map))) {
			// Every format a screen uses has at least four bytes to a pixel.
			const std::size_t row = static_cast<std::size_t>(width) * 4;
			bytes.resize(row * height);
			for (UINT y = 0; y < height; ++y) {
				std::memcpy(bytes.data() + row * y, static_cast<const std::uint8_t*>(map.pData) + static_cast<std::size_t>(map.RowPitch) * y, row);
			}
			a_context->Unmap(copy, 0);
		}
		copy->Release();
		return bytes;
	}

	// How many pixels differ, or -1 if they couldn't be read.
	int Changed(const std::vector<std::uint8_t>& a_before, const std::vector<std::uint8_t>& a_after)
	{
		if (a_before.empty() || a_before.size() != a_after.size()) {
			return -1;
		}
		int count = 0;
		for (std::size_t i = 0; i + 3 < a_before.size(); i += 4) {
			count += std::memcmp(a_before.data() + i, a_after.data() + i, 4) != 0;
		}
		return count;
	}
}

namespace draw3d
{
	int Model(RE::Inventory3DManager* a_preview, bool a_measure)
	{
		auto* renderer = a_measure ? RE::BSGraphics::Renderer::GetSingleton() : nullptr;
		if (!renderer) {
			a_preview->Render();
			return -1;
		}
		auto& data = renderer->GetRuntimeData();
		auto* device = reinterpret_cast<ID3D11Device*>(data.forwarder);
		auto* context = reinterpret_cast<ID3D11DeviceContext*>(data.context);
		auto* screen = reinterpret_cast<ID3D11RenderTargetView*>(data.renderWindows[0].renderView);
		if (!device || !context || !screen) {
			a_preview->Render();
			return -1;
		}

		const Target front(screen);
		const auto   before = Read(device, context, front);

		// Counts what the graphics card is asked to do during the call, wherever it is aimed.
		D3D11_QUERY_DESC desc{};
		desc.Query = D3D11_QUERY_PIPELINE_STATISTICS;
		ID3D11Query* query = nullptr;
		if (FAILED(device->CreateQuery(&desc, &query))) {
			query = nullptr;
		}
		if (query) {
			context->Begin(query);
		}
		a_preview->Render();
		D3D11_QUERY_DATA_PIPELINE_STATISTICS stats{};
		bool counted = false;
		if (query) {
			context->End(query);
			HRESULT result = S_FALSE;
			for (int i = 0; i < 100000 && result == S_FALSE; ++i) {
				result = context->GetData(query, &stats, sizeof(stats), 0);
			}
			counted = result == S_OK;
			query->Release();
		}
		const int changed = Changed(before, Read(device, context, front));

		if (logged < kLogged) {
			++logged;
			logger::info("3D draw: pixels changed on screen {}; counted {}, triangles sent {}, triangles kept {}, pixels shaded {}",
				changed, counted, stats.IAPrimitives, stats.CPrimitives, stats.PSInvocations);
		}
		return changed;
	}
}
