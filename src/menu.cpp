#include "config.hpp"

#include <SKSEMenuFramework.h>
#include <mutex>

namespace to
{
namespace
{
std::mutex captureLock;
KeyCapture capture;
bool cancelHovered{};
bool menuInputAvailable{};
bool meterHudAvailable{};
constexpr std::array names{"拾取","放下","投掷"};
constexpr std::array meterCorners{"左上","右上","左下","右下"};
static_assert(meterCorners.size()==toleranceMeterCornerCount);

bool __stdcall captureEvent(RE::InputEvent* event)
{
    auto* button = event ? event->AsButtonEvent() : nullptr;
    if (!button) return false;
    const auto key = buttonCode(*button);
    const std::scoped_lock guard(captureLock);
    if (!menuBlocksInput()) capture.cancel();
    return capture.input(key,button->IsDown(),button->IsUp(),key==mouseBase && cancelHovered);
}

void __stdcall menuEvent(SKSEMenuFramework::Model::EventType event)
{
    if (event != SKSEMenuFramework::Model::EventType::kCloseMenu) return;
    const std::scoped_lock guard(captureLock);
    capture.cancel();
    cancelHovered = false;
}

void showBindings()
{
    static std::string notice;
    std::optional<KeyCapture::Result> result;
    bool listening;
    {
        const std::scoped_lock guard(captureLock);
        result = capture.take();
        listening = capture.isListening();
        if (!listening) cancelHovered = false;
    }
    auto keys = getSettings().keys;
    auto apply = [&](const std::array<int,3>& next) {
        if (saveBindings(next)) {
            keys = next;
            notice = "按键已保存。";
            SKSE::log::info("Controls saved: Pick Up {}, Drop {}, Throw {}",
                            bindingName(keys[0]),bindingName(keys[1]),bindingName(keys[2]));
        } else {
            notice = "无法保存按键，详见 ThrowObject.log。";
        }
    };
    if (result) {
        auto next = keys;
        next[static_cast<std::size_t>(result->action)] = result->key;
        if (auto existing = matchingAction(keys,result->key); existing && *existing!=result->action) {
            notice = bindingName(result->key)+" 已绑定到 "+names[static_cast<std::size_t>(*existing)]+"。";
        } else apply(next);
    }

    ImGuiMCP::SeparatorText("按键");
    if (!menuInputAvailable) {
        ImGuiMCP::Text("当前 Menu Framework 版本缺少输入捕获接口。");
        return;
    }
    if (listening) {
        ImGuiMCP::Text("请按下任意按键或鼠标键……");
        const bool cancel = ImGuiMCP::Button("取消");
        const bool hovered = ImGuiMCP::IsItemHovered();
        const std::scoped_lock guard(captureLock);
        cancelHovered = hovered;
        if (cancel) capture.cancel();
    } else {
        for (std::size_t i=0;i<names.size();++i) {
            ImGuiMCP::PushID(static_cast<int>(i));
            ImGuiMCP::Text("%s：%s",names[i],bindingName(keys[i]).c_str());
            ImGuiMCP::SameLine();
            if (ImGuiMCP::Button("重新绑定")) {
                const std::scoped_lock guard(captureLock);
                capture.listen(static_cast<Action>(i));
                notice.clear();
            }
            ImGuiMCP::SameLine();
            ImGuiMCP::BeginDisabled(keys[i]==unbound);
            if (ImGuiMCP::Button("清除绑定")) {
                auto next = keys;
                next[i] = unbound;
                apply(next);
            }
            ImGuiMCP::EndDisabled();
            ImGuiMCP::PopID();
        }
        if (ImGuiMCP::Button("恢复默认")) apply(defaultBindings);
    }
    if (!notice.empty()) ImGuiMCP::Text("%s",notice.c_str());
}

void __stdcall renderToleranceMeter()
{
    static bool loggedCallback{};
    if (!loggedCallback) {
        loggedCallback = true;
        SKSE::log::info("Tolerance meter HUD callback is running");
    }
    const auto meter = readToleranceMeter();
    if (!meter || menuBlocksInput()) return;
    static const auto getViewport = GetMenuFrameworkFunction<ImGuiMCP::ImGuiViewport*(*)()>("igGetMainViewport");
    std::optional<ToleranceMeterPlacement> position;
    if (const auto* viewport = getViewport ? getViewport() : nullptr)
        position = placeToleranceMeter(meter->corner,viewport->Pos.x,viewport->Pos.y,
                                       viewport->Size.x,viewport->Size.y);
    if (!position) {
        const auto screen = RE::BSGraphics::Renderer::GetScreenSize();
        position = placeToleranceMeter(meter->corner,0.f,0.f,float(screen.width),float(screen.height));
    }
    if (!position) return;

    using namespace ImGuiMCP;
    SetNextWindowPos({position->x,position->y},ImGuiCond_Always,{position->pivotX,position->pivotY});
    static const auto setBackgroundAlpha = GetMenuFrameworkFunction<void(*)(float)>("igSetNextWindowBgAlpha");
    if (setBackgroundAlpha) setBackgroundAlpha(.62f);
    constexpr ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoFocusOnAppearing |
        ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoDocking;
    if (Begin("##ThrowObjectToleranceMeter",nullptr,flags)) {
        TextUnformatted(meter->text.c_str());
        static bool loggedDraw{};
        if (!loggedDraw) {
            loggedDraw = true;
            SKSE::log::info("Tolerance meter drew its first target");
        }
    }
    End();
}

void __stdcall render()
{
    static Settings draft = getSettings();
    static const char* saved = "";
    ImGuiMCP::Text("投掷物品 0.3.9 RC3");
    showBindings();
    ImGuiMCP::SeparatorText("投掷");
    ImGuiMCP::SliderFloat("基础投掷速度（米/秒）",&draft.metresPerSecond,4.0f,22.0f);
    ImGuiMCP::SliderFloat("通用力度倍率",&draft.force,0.5f,1.5f);
    ImGuiMCP::SliderFloat("重量与形状阻力",&draft.dragScale,0.0f,3.0f);
    ImGuiMCP::SliderFloat("瞄准射线距离（单位）",&draft.aimDistance,350.0f,9000.0f);
    ImGuiMCP::Checkbox("记录弹道",&draft.trajectoryDebug);
    ImGuiMCP::SeparatorText("物件处理");
    ImGuiMCP::SliderFloat("拾取距离（单位）",&draft.pickupDistance,45.0f,240.0f);
    ImGuiMCP::InputFloat3("手部偏移 XYZ",draft.xyz);
    ImGuiMCP::InputFloat3("手部旋转（度）",draft.angles);
    ImGuiMCP::SliderFloat("最大视觉缩放",&draft.handSize,0.6f,1.0f);
    if (ImGuiMCP::Button("重置手部偏移")) {
        auto defaults = Settings{};
        std::copy_n(defaults.xyz,3,draft.xyz);
        std::copy_n(defaults.angles,3,draft.angles);
        draft.handSize = defaults.handSize;
    }
    ImGuiMCP::SeparatorText("伤害与犯罪");
    ImGuiMCP::Checkbox("撞击伤害",&draft.damageEnabled);
    ImGuiMCP::Checkbox("投掷单手武器的近战伤害（为普通挥击的 50%）",&draft.weaponMeleeDamage);
    ImGuiMCP::SliderFloat("伤害倍率",&draft.damageScale,0.0f,4.0f);
    ImGuiMCP::SliderFloat("伤害上限",&draft.maxDamage,0.0f,100.0f);
    ImGuiMCP::Checkbox("自定义袭击赏金",&draft.crime);
    ImGuiMCP::SliderInt("每次袭击赏金",&draft.bounty,0,1000);
    ImGuiMCP::SeparatorText("NPC 耐受");
    ImGuiMCP::SliderInt("每日耐受下限",&draft.toleranceMin,1,toleranceMinLimit);
    draft.toleranceMax = toleranceRange(draft.toleranceMin,draft.toleranceMax).maximum;
    ImGuiMCP::SliderInt("每日耐受上限",&draft.toleranceMax,draft.toleranceMin,toleranceMaxLimit);
    ImGuiMCP::Text("新抽取使用此范围；已有耐受在游戏内 6:00 重置。");
    if (meterHudAvailable) {
        const bool toggled = ImGuiMCP::Checkbox("显示耐受条",&draft.toleranceMeter);
        bool moved = false;
        static const bool hasCombo = GetMenuFrameworkFunction<void*>("igCombo_Str_arr") != nullptr;
        if (hasCombo) {
            moved = ImGuiMCP::Combo("耐受条位置",&draft.toleranceMeterCorner,meterCorners.data(),
                                   toleranceMeterCornerCount);
        } else {
            ImGuiMCP::Text("耐受条位置：%s",meterCorners[draft.toleranceMeterCorner]);
            ImGuiMCP::SameLine();
            if ((moved = ImGuiMCP::Button("切换位置")))
                draft.toleranceMeterCorner = (draft.toleranceMeterCorner+1)%toleranceMeterCornerCount;
        }
        if (toggled || moved)
            saved = saveToleranceMeterSettings(draft.toleranceMeter,draft.toleranceMeterCorner) ?
                "耐受条已保存。" : "耐受条仅本次会话生效，设置无法保存。";
    } else {
        ImGuiMCP::Text("耐受条不可用，详见 ThrowObject.log。");
    }
    ImGuiMCP::SeparatorText("NPC 反应");
    ImGuiMCP::Checkbox("语音反应",&draft.reactions);
    ImGuiMCP::SliderFloat("反应距离",&draft.reactDistance,20.0f,230.0f);
    ImGuiMCP::SliderFloat("反应冷却（秒）",&draft.reactCooldown,2.0f,60.0f);
    if (ImGuiMCP::SliderFloat("调查下蹲最短（秒）",&draft.investigationKneel.minimum,1.f,60.f,"%.1f") &&
        draft.investigationKneel.maximum<draft.investigationKneel.minimum)
        draft.investigationKneel.maximum = draft.investigationKneel.minimum;
    ImGuiMCP::SliderFloat("调查下蹲最长（秒）",&draft.investigationKneel.maximum,
                         draft.investigationKneel.minimum,60.f,"%.1f");
    ImGuiMCP::SeparatorText("通用");
    ImGuiMCP::Checkbox("启用",&draft.enabled);
    ImGuiMCP::Checkbox("调试日志",&draft.log);
    if (ImGuiMCP::Button("重置玩法设置")) draft = Settings{};
    if (ImGuiMCP::Button("应用并保存玩法设置")) {
        draft.keys = getSettings().keys;
        saved = saveSettings(draft) ? "已保存。" : "无法写入 ThrowObject.ini。";
    }
    ImGuiMCP::Text("%s",saved);
}
}
void registerMenu()
{
    if (!SKSEMenuFramework::IsInstalled() ||
        !GetMenuFrameworkFunction<SKSEMenuFramework::Model::AddSectionItemFunction>("AddSectionItem") ||
        !GetMenuFrameworkFunction<void*>("igSeparatorText")) {
        SKSE::log::warn("Menu Framework 3 UI unavailable; using ThrowObject.ini");
        return;
    }
    // The v3 public export intentionally spells "Input" as "Inpout".
    if (auto registerInput = GetMenuFrameworkFunction<SKSEMenuFramework::Model::RegisterInputEventFuction>(
            "RegisterInpoutEvent")) {
        menuInputAvailable = registerInput(captureEvent) >= 0;
        if (auto registerEvent = GetMenuFrameworkFunction<SKSEMenuFramework::Model::RegisterEventFuction>(
            "RegisterEventPriority")) registerEvent(menuEvent,0.0f);
    }
    if (auto registerHud = GetMenuFrameworkFunction<SKSEMenuFramework::Model::RegisterHudElementFuction>(
            "RegisterHudElement");
        registerHud && GetMenuFrameworkFunction<void*>("igSetNextWindowPos") &&
        GetMenuFrameworkFunction<void*>("igBegin") && GetMenuFrameworkFunction<void*>("igEnd") &&
        GetMenuFrameworkFunction<void*>("igTextUnformatted")) {
        meterHudAvailable = registerHud(renderToleranceMeter)>=0;
    }
    SKSE::log::info("Menu Framework registered, button capture {}, tolerance HUD {}",
                    menuInputAvailable ? "available" : "unavailable",
                    meterHudAvailable ? "available" : "unavailable");
    SKSEMenuFramework::SetSection("投掷物品");
    SKSEMenuFramework::AddSectionItem("设置",render);
}

bool toleranceMeterAvailable() { return meterHudAvailable; }

bool menuBlocksInput()
{
    if (auto* window = SKSEMenuFramework::GetMainWindow(); window && window->IsOpen.load())
        return true;
    return SKSEMenuFramework::IsAnyBlockingWindowOpened();
}
}
