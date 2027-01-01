#pragma once

namespace type_database {

inline constexpr const char* Words[] = {
    "ImageQuality", "QualityRate", "ResolutionRate", "ResolutionScale", "RenderScale", "ScaleRate", "ResolutionMode", "DynamicResolution", "RenderResolution", "InternalResolution",
    "OutputResolution", "TargetResolution", "Upscal", "UpSampl", "Upsampl", "FSR", "PSSR", "Checkerboard", "Interlace", "RenderingMethod", "RenderSize", "RenderTargetSize", "ScreenSize",
    "OutputSize", "FrameBufferSize", "BackBufferSize", "RenderConfig", "GraphicsMode", "GraphicMode", "PerformanceMode", "FrameRateMode", "FramerateMode", "FramerateSetting", nullptr,
};

inline constexpr const char* Types[] = {
    "via.render.RenderConfig", "via.render.Renderer", "via.render.RenderOutput", "via.SceneView", "via.SceneManager", "via.render.UpscalingInterface", "via.render.FSR1UpscalingInterface",
    "via.render.FSR2UpscalingInterface", "via.render.FSR3UpscalingInterface", "via.render.PSSRUpscalingInterface", "via.render.RenderConfigAsset", "via.render.RenderConfigAssetHolder",
    "via.render.RenderTargetTextureResource", "via.render.Upscaling", "via.render.UpscalingManager", nullptr,
};

}
