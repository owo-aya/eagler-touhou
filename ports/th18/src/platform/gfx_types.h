#pragma once
#include <cstdint>

// TH18's actual rendering vocabulary. Numeric values retain the original
// state encoding; only the native backend translates them to Direct3D types.
struct GfxMatrix {
    float _11,_12,_13,_14;
    float _21,_22,_23,_24;
    float _31,_32,_33,_34;
    float _41,_42,_43,_44;
};
struct GfxViewport {uint32_t X,Y,Width,Height;float MinZ,MaxZ;};
struct GfxRect {int32_t left,top,right,bottom;};

enum GfxRenderState : uint32_t {
    GfxDepthTest=7, GfxDepthWrite=14, GfxAlphaTest=15,
    GfxSourceBlend=19, GfxDestinationBlend=20, GfxCull=22,
    GfxDepthCompare=23, GfxAlphaReference=24, GfxAlphaCompare=25,
    GfxBlend=27, GfxFog=28, GfxFogColor=34, GfxFogTable=35,
    GfxFogStart=36, GfxFogEnd=37, GfxRangeFog=48, GfxTextureFactor=60,
    GfxLighting=137, GfxVertexFog=140, GfxBlendOperation=171,
    GfxScissor=174, GfxSeparateAlphaBlend=206,
    GfxSourceAlphaBlend=207, GfxDestinationAlphaBlend=208, GfxAlphaBlendOperation=209
};
enum GfxTextureStage : uint32_t {
    GfxColorOperation=1, GfxColorArgument1=2, GfxColorArgument2=3,
    GfxAlphaOperation=4, GfxAlphaArgument1=5, GfxAlphaArgument2=6,
    GfxTextureTransform=24, GfxColorArgument0=26, GfxAlphaArgument0=27
};
enum GfxSamplerState : uint32_t {
    GfxAddressU=1, GfxAddressV=2, GfxAddressW=3,
    GfxMagFilter=5, GfxMinFilter=6, GfxMipFilter=7
};
enum GfxTransform : uint32_t {GfxView=2,GfxProjection=3,GfxTextureMatrix=16,GfxWorld=256};
enum GfxPrimitive : uint32_t {GfxLineStrip=3,GfxTriangles=4,GfxTriangleStrip=5,GfxTriangleFan=6};
enum GfxPixelFormat : uint32_t {
    GfxUnknownFormat=0,GfxArgb8888=21,GfxRgb565=23,GfxArgb1555=25,
    GfxArgb4444=26,GfxArgb8332=29,GfxGray8=50
};
enum GfxAddress : uint32_t {GfxRepeat=1,GfxMirror=2,GfxClamp=3};
enum GfxFilter : uint32_t {GfxNoFilter=0,GfxPoint=1,GfxLinear=2};
enum GfxBlendFactor : uint32_t {
    GfxBlendZero=1,GfxBlendOne=2,GfxInverseSourceColor=4,GfxSourceAlpha=5,
    GfxInverseSourceAlpha=6,GfxDestinationAlpha=7,GfxInverseDestinationAlpha=8,
    GfxDestinationColor=9,GfxInverseDestinationColor=10
};
enum GfxBlendEquation : uint32_t {GfxBlendAdd=1,GfxBlendReverseSubtract=3,GfxBlendMin=4,GfxBlendMax=5};
enum GfxCompare : uint32_t {GfxLessEqual=4,GfxGreaterEqual=7,GfxAlways=8};
enum GfxTextureOperation : uint32_t {GfxSelectArgument1=2,GfxSelectArgument2=3,GfxModulate=4};
enum GfxTextureArgument : uint32_t {GfxDiffuse=0,GfxCurrent=1,GfxTexture=2,GfxFactor=3};
enum GfxFogMode : uint32_t {GfxNoFog=0,GfxLinearFog=3};
constexpr uint32_t GfxCullNone=1,GfxTextureCoordinates2=2;
constexpr uint32_t GfxClearColor=1,GfxClearDepth=2;
constexpr uint32_t GfxPositionMask=0x400e,GfxPosition=0x002,GfxScreenPosition=0x004,
                   GfxVertexColor=0x040,GfxTextureCoordinates=0x100;
