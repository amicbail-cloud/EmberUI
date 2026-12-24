#include "Draw3D.h"

#include <d3d11.h>

#include <cstring>
#include <vector>

namespace
{
	constexpr UINT kBox = 600;        // the square measured in the middle of the screen, in pixels
	constexpr int  kMeasures = 8;     // how many times in a session

	int  measured = 0;
	bool useBackbuffer = false;  // set if the model only lands when the screen itself is bound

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
	void Model(RE::Inventory3DManager* a_preview, bool a_measure)
	{
		auto* renderer = RE::BSGraphics::Renderer::GetSingleton();
		if (!renderer) {
			a_preview->Render();
			return;
		}
		auto& data = renderer->GetRuntimeData();
		auto* device = reinterpret_cast<ID3D11Device*>(data.forwarder);
		auto* context = reinterpret_cast<ID3D11DeviceContext*>(data.context);
		auto* screen = reinterpret_cast<ID3D11RenderTargetView*>(data.renderWindows[0].renderView);
		if (!device || !context || !screen) {
			a_preview->Render();
			return;
		}

		a_measure = a_measure && measured < kMeasures;
		// Measure both ways: as the game left things, then with the screen bound.
		const bool bind = a_measure && measured % 2 == 1 ? true : useBackbuffer;

		ID3D11RenderTargetView* bound = nullptr;
		ID3D11DepthStencilView* depth = nullptr;
		context->OMGetRenderTargets(1, &bound, &depth);
		if (bind) {
			context->OMSetRenderTargets(1, &screen, nullptr);
		}

		if (!a_measure) {
			a_preview->Render();
		} else {
			const Target front(screen);
			const Target held(bound);
			const bool   same = front.texture && front.texture == held.texture;
			const auto   frontBefore = Read(device, context, front);
			const auto   heldBefore = Read(device, context, held);
			a_preview->Render();
			const int onScreen = Changed(frontBefore, Read(device, context, front));
			const int onHeld = Changed(heldBefore, Read(device, context, held));
			logger::info("3D draw: screen {}x{} format {} samples {}; bound {}x{} format {} (same as screen: {}); screen bound by us: {}; "
						 "pixels changed on screen {}, in bound target {}",
				front.desc.Width, front.desc.Height, static_cast<int>(front.desc.Format), front.desc.SampleDesc.Count,
				held.desc.Width, held.desc.Height, static_cast<int>(held.desc.Format), same, bind, onScreen, onHeld);
			if (bind && onScreen > 0 && !useBackbuffer) {
				useBackbuffer = true;
				logger::info("3D draw: keeping the screen bound for the model");
			}
			++measured;
		}

		if (bind) {
			context->OMSetRenderTargets(1, &bound, depth);
		}
		if (bound) {
			bound->Release();
		}
		if (depth) {
			depth->Release();
		}
	}
}
