#include "devgui/windows/WindowInfo.h"

#include "devgui/DevGuiManager.h"
#include "devgui/categories/info/CategoryInfCappy.h"
#include "devgui/categories/info/CategoryInfInput.h"
#include "devgui/categories/info/CategoryInfPlayer.h"
#include "devgui/categories/info/CategoryInfScene.h"
#include "devgui/categories/info/CategoryInfSensors.h"
#include "devgui/categories/info/CategoryInfSequence.h"
#include "devgui/categories/info/CategoryInfStats.h"

#include <cstring>

#include "devgui/categories/CategoryBase.h"
#include "imgui.h"

void WindowInfo::drawPage(const char* page) {
    ImGui::SetWindowFontScale(DevGuiManager::cWindowFontScale);
    if (!ImGui::BeginTabBar("Categories"))
        return;
    for (int i = 0; i < mCategories.size(); i++) {
        auto* entry = mCategories.at(i);
        const bool isPage = strcmp(entry->getCategoryName(), page) == 0;
        if (ImGui::BeginTabItem(entry->getCategoryName(), NULL, isPage ? ImGuiTabItemFlags_SetSelected : 0)) {
            if (isPage)
                entry->updateCatDisplay();
            ImGui::EndTabItem();
        }
    }
    ImGui::EndTabBar();
}

WindowInfo::WindowInfo(DevGuiManager* parent, const char* winName, bool isActiveByDefault) : WindowBase(parent, winName, isActiveByDefault) {
    createCategory<CategoryInfSequence>("Sequence", "Sequence Information");
    createCategory<CategoryInfScene>("Scene", "Scene Information");
    createCategory<CategoryInfPlayer>("Player", "Player Information");
    createCategory<CategoryInfCappy>("Cappy", "Cappy Information");
    createCategory<CategoryInfSensors>("Sensors", "Hiit Sensor Information");
    createCategory<CategoryInfStats>("Stats", "Stats Information");
    createCategory<CategoryInfInput>("Input", "Input Information");
}
