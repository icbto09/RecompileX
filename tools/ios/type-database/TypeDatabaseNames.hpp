#pragma once

namespace type_database {

inline constexpr const char* Words[] = {
    "ImageQuality", "QualityRate", "QualityMode", "RenderScale", "ResolutionScale", "ResolutionRate", "ResolutionMode", "ResolutionQuality", "ResolutionSetting",
    "DynamicResolution", "RenderResolution", "InternalResolution", "OutputResolution", "TargetResolution", "SuperResolution", "ScreenPercentage", "ScalingRate", "ScaleRate",
    "Upscal", "UpScal", "Upsampl", "UpSampl", "FidelityFX", "FSR", "PSSR", "Checkerboard", "CheckerBoard", "Interlace", "RenderingMethod",
    "RenderSize", "RenderingSize", "RenderTargetSize", "RenderTargetScale", "SceneViewSize", "ScreenSize", "OutputSize", "FrameBufferSize", "BackBufferSize",
    "RenderConfig", "GraphicsMode", "GraphicMode", "PerformanceMode", "FrameRateMode", "FramerateMode", "config.ini", "local_config", nullptr,
};

inline constexpr const char* Types[] = {
    "Renderer", "RenderConfig", "RenderOutput", "RenderSetting", "RenderSettings", "SceneView", "SceneManager", "GraphicsSetting", "GraphicsSettings", "DynamicResolution", "UpscaleSetting", nullptr,
};

}
