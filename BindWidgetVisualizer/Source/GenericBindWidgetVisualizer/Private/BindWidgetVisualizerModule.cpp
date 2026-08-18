#include "BindWidgetVisualizerModule.h"
#include "BindWidgetExtender.h"

#define LOCTEXT_NAMESPACE "FBindWidgetVisualizerModule"

void FBindWidgetVisualizerModule::StartupModule()
{
    FBindWidgetExtender::Register();
}

void FBindWidgetVisualizerModule::ShutdownModule()
{
    FBindWidgetExtender::Unregister();
}

IMPLEMENT_MODULE(FBindWidgetVisualizerModule, GenericBindWidgetVisualizer)

#undef LOCTEXT_NAMESPACE
