ON_MOD_LOAD()
{
    logger->SetTag("RenderExt32");
    logger->Info("Extended Rendering loaded");
    LoadRenderSettings();
}
