#pragma once
#include <rex/ui/imgui_dialog.h>

#include <filesystem>
#include <functional>
#include <memory>

namespace rex::ui {
class ImmediateDrawer;
}
namespace peggle2 {
std::unique_ptr<rex::ui::ImGuiDialog> StartMovie(rex::ui::ImGuiDrawer*,
                                                 rex::ui::ImmediateDrawer*,
                                                 const std::filesystem::path&,
                                                 std::function<void()>);
}