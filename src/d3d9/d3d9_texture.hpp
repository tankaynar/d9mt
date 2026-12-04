#pragma once

#include "d9mt_allocstats.hpp"
#include "com/com_object.hpp"
#include "d3d9_trace.hpp"
#include "dxmt_texture.hpp"
#include "d3d9_format.hpp"
#include <d3d9.h>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <vector>

namespace dxmt {

class D3D9Device;
class D3D9TextureSurface;

static constexpr UINT kGuardBytes = 4096;
class D3D9Texture2D final : public ComObjectClamp<IDirect3DTexture9> {
public:
  D3D9Texture2D(D3D9Device *device, UINT width, UINT height, UINT levels,
                 D3DFORMAT format, Rc<Texture> texture, TextureViewKey viewKey)
      : device_(device), width_(width), height_(height), format_(format),
        texture_(std::move(texture)), viewKey_(viewKey) {
    if (levels == 0)
      levels = (UINT)std::floor(std::log2((double)std::max(width, height))) + 1;
    levelCount_ = levels;

    // Allocate per-level staging data
    UINT mipW = width, mipH = height;
    for (UINT i = 0; i < levelCount_; i++) {
      MipLevel mip;
      mip.width = mipW;
      mip.height = mipH;
      mip.pitch = D3D9FormatPitch(format, mipW);
      mip.dataSize = D3D9FormatMipSize(format, mipW, mipH);
      if (!IsCompressedFormat(format)) {
        // D3D9 drivers return DWORD-aligned row pitches; games write whole DWORDs per row (GTA SA mods wrote
        // past 1-byte L8 1x1/2x2 mips).
        mip.pitch = (mip.pitch + 3) & ~3u;
        mip.dataSize = mip.pitch * mipH;
      }
      mip.data = std::malloc(mip.dataSize + kGuardBytes);
      d9mt_allocstats::add(d9mt_allocstats::TexMip, mip.dataSize + kGuardBytes);
      std::memset(mip.data, 0, mip.dataSize);
      std::memset(static_cast<uint8_t *>(mip.data) + mip.dataSize, 0xCD, kGuardBytes);
      mip.dirty = false;
      mips_.push_back(mip);
      mipW = std::max(1u, mipW / 2);
      mipH = std::max(1u, mipH / 2);
    }
  }

  ~D3D9Texture2D() {
    destroySurfaces();
    for (auto &mip : mips_) {
      if (mip.data) std::free(mip.data);
    }
  }

  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void **ppvObj) final { D9MT_TRACE();
    if (!ppvObj) return D9MT_FAIL(E_POINTER);
    *ppvObj = nullptr;
    if (riid == __uuidof(IUnknown) || riid == __uuidof(IDirect3DResource9) ||
        riid == __uuidof(IDirect3DBaseTexture9) || riid == __uuidof(IDirect3DTexture9)) {
      *ppvObj = ref(this);
      return S_OK;
    }
    return D9MT_FAIL(E_NOINTERFACE);
  }

  // IDirect3DResource9
  HRESULT STDMETHODCALLTYPE GetDevice(IDirect3DDevice9 **ppDevice) final { D9MT_TRACE(); return D9MT_FAIL(D3DERR_INVALIDCALL); }
  HRESULT STDMETHODCALLTYPE SetPrivateData(REFGUID, const void *, DWORD, DWORD) final { D9MT_TRACE(); return D9MT_FAIL(D3DERR_INVALIDCALL); }
  HRESULT STDMETHODCALLTYPE GetPrivateData(REFGUID, void *, DWORD *) final { D9MT_TRACE(); return D9MT_FAIL(D3DERR_INVALIDCALL); }
  HRESULT STDMETHODCALLTYPE FreePrivateData(REFGUID) final { D9MT_TRACE(); return D9MT_FAIL(D3DERR_INVALIDCALL); }
  DWORD STDMETHODCALLTYPE SetPriority(DWORD) final { D9MT_TRACE(); return 0; }
  DWORD STDMETHODCALLTYPE GetPriority() final { D9MT_TRACE(); return 0; }
  void STDMETHODCALLTYPE PreLoad() final { D9MT_TRACE();}
  D3DRESOURCETYPE STDMETHODCALLTYPE GetType() final { D9MT_TRACE(); return D3DRTYPE_TEXTURE; }

  // IDirect3DBaseTexture9
  DWORD STDMETHODCALLTYPE SetLOD(DWORD) final { D9MT_TRACE(); return 0; }
  DWORD STDMETHODCALLTYPE GetLOD() final { D9MT_TRACE(); return 0; }
  DWORD STDMETHODCALLTYPE GetLevelCount() final { D9MT_TRACE(); return levelCount_; }
  HRESULT STDMETHODCALLTYPE SetAutoGenFilterType(D3DTEXTUREFILTERTYPE) final { D9MT_TRACE(); return S_OK; }
  D3DTEXTUREFILTERTYPE STDMETHODCALLTYPE GetAutoGenFilterType() final { D9MT_TRACE(); return D3DTEXF_NONE; }
  void STDMETHODCALLTYPE GenerateMipSubLevels() final { D9MT_TRACE();}

  // IDirect3DTexture9
  HRESULT STDMETHODCALLTYPE GetLevelDesc(UINT Level, D3DSURFACE_DESC *pDesc) final { D9MT_TRACE();
    if (Level >= levelCount_ || !pDesc) return D9MT_FAIL(D3DERR_INVALIDCALL);
    pDesc->Format = format_;
    pDesc->Type = D3DRTYPE_SURFACE;
    pDesc->Usage = usage_;
    pDesc->Pool = pool_;
    pDesc->MultiSampleType = D3DMULTISAMPLE_NONE;
    pDesc->MultiSampleQuality = 0;
    pDesc->Width = mips_[Level].width;
    pDesc->Height = mips_[Level].height;
    return S_OK;
  }

  HRESULT STDMETHODCALLTYPE GetSurfaceLevel(UINT Level, IDirect3DSurface9 **ppSurfaceLevel) final;

  HRESULT STDMETHODCALLTYPE LockRect(UINT Level, D3DLOCKED_RECT *pLockedRect, const RECT *pRect, DWORD Flags) final { D9MT_TRACE();
    if (Level >= levelCount_ || !pLockedRect) return D9MT_FAIL(D3DERR_INVALIDCALL);
    auto &mip = mips_[Level];
    pLockedRect->Pitch = mip.pitch;
    if (pRect) {
      // Return pointer to the sub-rect origin within the mip buffer
      if (IsCompressedFormat(format_)) {
        // pitch is per row of 4x4 blocks
        pLockedRect->pBits = static_cast<uint8_t *>(mip.data)
          + (pRect->top / 4) * mip.pitch + (pRect->left / 4) * D3D9FormatBlockSize(format_);
      } else {
        UINT bytesPerPixel = D3D9FormatBytesPerPixel(format_);
        pLockedRect->pBits = static_cast<uint8_t *>(mip.data)
          + pRect->top * mip.pitch + pRect->left * bytesPerPixel;
      }
    } else {
      pLockedRect->pBits = mip.data;
    }
    if (!(Flags & D3DLOCK_NO_DIRTY_UPDATE))
      mip.dirty = true;
    return S_OK;
  }

  HRESULT STDMETHODCALLTYPE UnlockRect(UINT Level) final { D9MT_TRACE();
    if (Level >= levelCount_) return D9MT_FAIL(D3DERR_INVALIDCALL);
    auto &mip = mips_[Level];
    auto *guard = static_cast<uint8_t *>(mip.data) + mip.dataSize;
    for (UINT i = 0; i < kGuardBytes; i++) {
      if (guard[i] != 0xCD) {
        static int reported = 0;
        if (reported++ < 20)
          Logger::err(str::format("D3D9: texture overflow! fmt=", (uint32_t)format_, " ", width_, "x", height_,
                                  " level=", Level, " (", mip.width, "x", mip.height, ") size=", mip.dataSize,
                                  " pitch=", mip.pitch, " overrun>=", i + 1));
        std::memset(guard, 0xCD, kGuardBytes);
        break;
      }
    }
    return S_OK;
  }

  HRESULT STDMETHODCALLTYPE AddDirtyRect(const RECT *) final { D9MT_TRACE(); return S_OK; }

  // Internal accessors
  Rc<Texture> &texture() { return texture_; }
  TextureViewKey viewKey() const { return viewKey_; }
  UINT width() const { return width_; }
  UINT height() const { return height_; }
  D3DFORMAT format() const { return format_; }
  // Creation usage/pool, reported by GetLevelDesc. RenderWare checks desc.Usage & D3DUSAGE_RENDERTARGET on a camera
  // texture's surface: without it, it renders into the backbuffer and copies out (GTA SA + V HUD: the radar pass
  // after the scene blacked out the left 1024 px of the screen).
  void setUsagePool(DWORD usage, D3DPOOL pool) { usage_ = usage; pool_ = pool; }
  UINT levelCount() const { return levelCount_; }

  bool isAnyDirty() const {
    for (auto &mip : mips_)
      if (mip.dirty) return true;
    return false;
  }

  void uploadDirtyLevels(WMT::Texture mtlTexture) {
    bool compressed = IsCompressedFormat(format_);
    for (UINT i = 0; i < levelCount_; i++) {
      auto &mip = mips_[i];
      if (!mip.dirty) continue;

      WMTOrigin origin = {0, 0, 0};
      WMTSize size = {mip.width, mip.height, 1};
      if (compressed) {
        uint32_t rows = (mip.height + 3) / 4;
        mtlTexture.replaceRegion(origin, size, i, 0, mip.data, mip.pitch, mip.pitch * rows);
      } else if (format_ == D3DFMT_A4R4G4B4) {
        // Convert A4R4G4B4 (2bpp) → BGRA8 (4bpp) for upload
        uint32_t gpuPitch = mip.width * 4;
        std::vector<uint32_t> converted(mip.width * mip.height);
        auto *src16 = (const uint16_t *)mip.data;
        for (UINT row = 0; row < mip.height; row++) {
          for (UINT col = 0; col < mip.width; col++) {
            uint16_t px = src16[row * (mip.pitch / 2) + col];
            // D3D9 A4R4G4B4: A(15-12) R(11-8) G(7-4) B(3-0)
            uint8_t a4 = (px >> 12) & 0xF;
            uint8_t r4 = (px >> 8) & 0xF;
            uint8_t g4 = (px >> 4) & 0xF;
            uint8_t b4 = px & 0xF;
            // Expand 4-bit to 8-bit: val * 17 = val * 255 / 15
            // Pack as BGRA8 (little-endian: bytes B, G, R, A)
            converted[row * mip.width + col] =
              (uint32_t)(b4 * 17) |
              ((uint32_t)(g4 * 17) << 8) |
              ((uint32_t)(r4 * 17) << 16) |
              ((uint32_t)(a4 * 17) << 24);
          }
        }
        mtlTexture.replaceRegion(origin, size, i, 0, converted.data(), gpuPitch, 0);
      } else {
        mtlTexture.replaceRegion(origin, size, i, 0, mip.data, mip.pitch, 0);
      }
      mip.dirty = false;
    }
  }

  // Staged upload: copies mip data to a staging buffer and emits a blit command
  // into the current command chunk. This avoids the replaceRegion race where
  // the CPU overwrites shared texture data while the GPU still reads it.
  void uploadDirtyLevelsStaged(Rc<Texture> &gpuTex, dxmt::CommandQueue &queue) {
    bool compressed = IsCompressedFormat(format_);
    for (UINT i = 0; i < levelCount_; i++) {
      auto &mip = mips_[i];
      if (!mip.dirty) continue;

      const void *srcData = mip.data;
      UINT srcPitch = mip.pitch;
      UINT uploadHeight = mip.height;
      UINT uploadPitch = srcPitch;

      // Handle format conversions
      std::vector<uint32_t> convertedBuf;
      if (format_ == D3DFMT_A4R4G4B4) {
        uploadPitch = mip.width * 4;
        convertedBuf.resize(mip.width * mip.height);
        auto *src16 = (const uint16_t *)mip.data;
        for (UINT row = 0; row < mip.height; row++) {
          for (UINT col = 0; col < mip.width; col++) {
            uint16_t px = src16[row * (srcPitch / 2) + col];
            uint8_t a4 = (px >> 12) & 0xF;
            uint8_t r4 = (px >> 8) & 0xF;
            uint8_t g4 = (px >> 4) & 0xF;
            uint8_t b4 = px & 0xF;
            convertedBuf[row * mip.width + col] =
              (uint32_t)(b4 * 17) | ((uint32_t)(g4 * 17) << 8) |
              ((uint32_t)(r4 * 17) << 16) | ((uint32_t)(a4 * 17) << 24);
          }
        }
        srcData = convertedBuf.data();
        srcPitch = uploadPitch;
      }

      if (compressed)
        uploadHeight = (mip.height + 3) / 4;

      size_t uploadSize = (size_t)uploadPitch * uploadHeight;
      auto staging = queue.AllocateTransientBuffer(uploadSize, 16);
      std::memcpy(staging.cpu_ptr, srcData, uploadSize);

      auto chunk = queue.CurrentChunk();
      chunk->emitcc([
        tex = gpuTex,
        stagingBuf = staging.buffer.handle,
        stagingOff = (uint64_t)staging.offset,
        w = mip.width, h = mip.height,
        pitch = uploadPitch, level = i
      ](ArgumentEncodingContext &ctx) mutable {
        ctx.startBlitPass();
        auto dstHandle = ctx.access(tex, (unsigned)level, 0u, DXMT_ENCODER_RESOURCE_ACESS_WRITE);
        auto &blitCmd = ctx.encodeBlitCommand<wmtcmd_blit_copy_from_buffer_to_texture>();
        blitCmd.type = WMTBlitCommandCopyFromBufferToTexture;
        blitCmd.src = stagingBuf;
        blitCmd.src_offset = stagingOff;
        blitCmd.bytes_per_row = pitch;
        blitCmd.bytes_per_image = 0;
        blitCmd.dst = dstHandle;
        blitCmd.level = level;
        blitCmd.slice = 0;
        blitCmd.origin = {0, 0, 0};
        blitCmd.size = {w, h, 1};
        ctx.endPass();
      });

      mip.dirty = false;
    }
  }

  // Legacy accessors for backward compat with single-level path
  bool isDirty() const { return isAnyDirty(); }
  void clearDirty() {
    for (auto &mip : mips_) mip.dirty = false;
  }
  const void *data() const { return mips_[0].data; }
  UINT pitch() const { return mips_[0].pitch; }

private:
  struct MipLevel {
    UINT width;
    UINT height;
    UINT pitch;
    size_t dataSize;
    void *data = nullptr;
    bool dirty = false;
  };

  D3D9Device *device_;
  UINT width_;
  UINT height_;
  D3DFORMAT format_;
  UINT levelCount_;
  std::vector<MipLevel> mips_;
  DWORD usage_ = 0;
  D3DPOOL pool_ = D3DPOOL_MANAGED;
  // One surface object per level, like D3D9 (apps compare surface pointers). Owned by the texture; their
  // AddRef/Release forward to it.
  std::vector<D3D9TextureSurface *> surfaces_;
  void destroySurfaces();

  Rc<Texture> texture_;
  TextureViewKey viewKey_;
};

// Lightweight surface wrapper for GetSurfaceLevel — delegates Lock/Unlock to parent texture mip
class D3D9TextureSurface final : public ComObjectClamp<IDirect3DSurface9> {
public:
  D3D9TextureSurface(D3D9Texture2D *parent, UINT level)
      : parent_(parent), level_(level) {}

  // A texture's surfaces share its reference count (D3D9 semantics): the surface lives as long as the texture.
  ULONG STDMETHODCALLTYPE AddRef() final { return parent_->AddRef(); }
  ULONG STDMETHODCALLTYPE Release() final { return parent_->Release(); }

  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void **ppvObj) final { D9MT_TRACE();
    if (!ppvObj) return D9MT_FAIL(E_POINTER);
    *ppvObj = nullptr;
    if (riid == __uuidof(IUnknown) || riid == __uuidof(IDirect3DResource9) ||
        riid == __uuidof(IDirect3DSurface9)) {
      *ppvObj = ref(this);
      return S_OK;
    }
    return D9MT_FAIL(E_NOINTERFACE);
  }

  HRESULT STDMETHODCALLTYPE GetDevice(IDirect3DDevice9 **) final { D9MT_TRACE(); return D9MT_FAIL(D3DERR_INVALIDCALL); }
  HRESULT STDMETHODCALLTYPE SetPrivateData(REFGUID, const void *, DWORD, DWORD) final { D9MT_TRACE(); return D9MT_FAIL(D3DERR_INVALIDCALL); }
  HRESULT STDMETHODCALLTYPE GetPrivateData(REFGUID, void *, DWORD *) final { D9MT_TRACE(); return D9MT_FAIL(D3DERR_INVALIDCALL); }
  HRESULT STDMETHODCALLTYPE FreePrivateData(REFGUID) final { D9MT_TRACE(); return D9MT_FAIL(D3DERR_INVALIDCALL); }
  DWORD STDMETHODCALLTYPE SetPriority(DWORD) final { D9MT_TRACE(); return 0; }
  DWORD STDMETHODCALLTYPE GetPriority() final { D9MT_TRACE(); return 0; }
  void STDMETHODCALLTYPE PreLoad() final { D9MT_TRACE();}
  D3DRESOURCETYPE STDMETHODCALLTYPE GetType() final { D9MT_TRACE(); return D3DRTYPE_SURFACE; }

  HRESULT STDMETHODCALLTYPE GetContainer(REFIID riid, void **ppContainer) final { D9MT_TRACE();
    if (!ppContainer) return D9MT_FAIL(E_POINTER);
    return parent_->QueryInterface(riid, ppContainer);
  }

  HRESULT STDMETHODCALLTYPE GetDesc(D3DSURFACE_DESC *pDesc) final { D9MT_TRACE();
    return parent_->GetLevelDesc(level_, pDesc);
  }

  HRESULT STDMETHODCALLTYPE LockRect(D3DLOCKED_RECT *pLockedRect, const RECT *pRect, DWORD Flags) final { D9MT_TRACE();
    return parent_->LockRect(level_, pLockedRect, pRect, Flags);
  }

  HRESULT STDMETHODCALLTYPE UnlockRect() final { D9MT_TRACE();
    return parent_->UnlockRect(level_);
  }

  HRESULT STDMETHODCALLTYPE GetDC(HDC *) final { D9MT_TRACE(); return D9MT_FAIL(D3DERR_INVALIDCALL); }
  HRESULT STDMETHODCALLTYPE ReleaseDC(HDC) final { D9MT_TRACE(); return D9MT_FAIL(D3DERR_INVALIDCALL); }

  // Internal accessors for render target usage
  Rc<Texture> &texture() { return parent_->texture(); }
  TextureViewKey viewKey() const { return parent_->viewKey(); }
  WMTPixelFormat mtlFormat() const { return parent_->texture()->pixelFormat(); }
  D3D9Texture2D *parentTexture() const { return parent_; }

private:
  D3D9Texture2D *parent_;
  UINT level_;
};

// Deferred implementation — needs D3D9TextureSurface to be complete
inline HRESULT STDMETHODCALLTYPE D3D9Texture2D::GetSurfaceLevel(UINT Level, IDirect3DSurface9 **ppSurfaceLevel) { D9MT_TRACE();
  if (Level >= levelCount_ || !ppSurfaceLevel) return D9MT_FAIL(D3DERR_INVALIDCALL);
  if (surfaces_.size() < levelCount_) surfaces_.resize(levelCount_, nullptr);
  if (!surfaces_[Level]) surfaces_[Level] = new D3D9TextureSurface(this, Level);
  *ppSurfaceLevel = ref(surfaces_[Level]);
  return S_OK;
}

inline void D3D9Texture2D::destroySurfaces() {
  for (auto *surf : surfaces_) delete surf;
  surfaces_.clear();
}

} // namespace dxmt
