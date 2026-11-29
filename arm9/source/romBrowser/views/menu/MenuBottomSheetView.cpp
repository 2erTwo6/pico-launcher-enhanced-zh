#include "common.h"
#include <algorithm>
#include <iterator>
#include "core/mini-printf.h"
#include "gui/GraphicsContext.h"
#include "gui/VramContext.h"
#include "gui/OamBuilder.h"
#include "gui/palette/GradientPalette.h"
#include "gui/input/InputProvider.h"
#include "gui/FocusManager.h"
#include "core/math/RgbMixer.h"
#include "themes/material/MaterialColorScheme.h"
#include "themes/IFontRepository.h"
#include "../MarkerColors.h"
#include "cheatSelector.h"
#include "recentIcon.h"
#include "smallHeartIconFilled.h"
#include "statsIcon.h"
#include "trashIcon.h"
#include "plusIcon.h"
#include "languageIcon.h"
#include "heartIcon.h"
#include "checkIcon.h"
#include "infoIcon.h"
#include "MenuBottomSheetView.h"

// Placed from the sheet's top edge, which rests at y 32 once the sheet is open.
#define TITLE_X             20
#define TITLE_Y             16

// The about button shares the title row, where the display settings sheet
// keeps its theme button.
#define ABOUT_BUTTON_X      212
#define ABOUT_BUTTON_Y      (TITLE_Y - 7)

// Two cells per row over the 224 px the recents list uses. Rows sit 26 apart
// so the 24 px items keep a hairline between them; the fourth ends at 142,
// screen y 174, with the sheet's rounded edge below it. A fifth would end past
// the screen, so every row holds two entries.
#define ITEMS_X             16
#define CELL_WIDTH          112
#define ROWS_Y              40
#define ROW_SPACING         26

// Inside an item. A language's two Han characters take 24 px of the 34,
// leaving the name 48, enough for "语言".
#define ICON_DX             4
#define ICON_DY             4
#define ICON_SIZE           16
#define NAME_DX             26
#define NAME_DY             4
#define STATE_WIDTH         34
#define STATE_DY            7
// "仅通关", the completed filter's longest state, takes 36 px (three Han
// characters at 12 px) and leaves the name 42, enough for "通关".
#define SHORT_STATE_WIDTH   40

// In the save picker's entries, which have no icon: "16/11" takes 30 of the 32 px
// in the dot-matrix font, leaving the name 68, enough for "+ 新建存档".
#define SAVE_PICKER_NAME_DX 8
#define DATE_WIDTH          32

// The recents list's highlight sprite: 64 px wide, laid end to end.
#define SELECTOR_WIDTH      64

namespace
{
    struct MenuEntry
    {
        const char* name;
        int row;
        int column;
    };
}

// In the order of MenuBottomSheetView::Item.
static constexpr MenuEntry kEntries[] =
{
    { "最近游玩", 0, 0 },
    { "收藏", 0, 1 },
    { "统计", 1, 0 },
    { "删除游戏", 1, 1 },
    { "新建存档", 2, 0 },
    { "语言", 2, 1 },
    { "仅收藏", 3, 0 },
    { "通关", 3, 1 }
};

static const char* GetCompletedFilterName(CompletedFilter completedFilter)
{
    return completedFilter == CompletedFilter::Hidden ? "隐藏"
        : completedFilter == CompletedFilter::Only ? "仅通关" : "全部";
}

// By PicoLoaderGameLanguage, from Japanese to Korean. Two characters each: the
// 34 px the state has at the end of a 112 px cell holds no more than that.
static constexpr const char* kGameLanguageNames[] =
    { "日语", "英语", "法语", "德语", "意语", "西语", "中文", "韩语" };

static const char* GetGameLanguageName(PicoLoaderGameLanguage gameLanguage)
{
    return gameLanguage == PLOAD_GAME_LANGUAGE_AUTO ? "主机" : kGameLanguageNames[gameLanguage];
}

MenuItemView::MenuItemView(IMenuItemHost* sheet, int index, int width, const char* name,
    const char* stateText, const Rgb<8, 8, 8>& activeColor,
    const MaterialColorScheme* materialColorScheme, const IFontRepository* fontRepository, Layout layout)
    : _sheet(sheet), _index(index), _width(width)
    , _nameX(layout == Layout::SavePicker ? SAVE_PICKER_NAME_DX : NAME_DX)
    , _stateWidth(layout == Layout::SavePicker ? DATE_WIDTH
        : layout == Layout::MenuShortState ? SHORT_STATE_WIDTH : STATE_WIDTH)
    , _activeColor(activeColor), _materialColorScheme(materialColorScheme)
{
    int nameWidth = width - _nameX - 4 - (stateText ? _stateWidth : 0);
    // 24 holds a save's name, which is up to 20 characters
    _nameLabel = Label2DView::CreateShared(nameWidth, 16, 24, fontRepository->GetFont(FontType::Regular10));
    _nameLabel->SetEllipsisStyle(LabelView::EllipsisStyle::Ellipsis);
    _nameLabel->SetText(name);
    AddChildTail(_nameLabel.GetPointer());
    if (stateText)
    {
        // the language names are two Han characters; the completed filter's states
        // have their own width (see SHORT_STATE_WIDTH)
        _stateLabel = Label2DView::CreateShared(_stateWidth, 16, 8, fontRepository->GetFont(FontType::Medium7_5));
        _stateLabel->SetHorizontalAlignment(Alignment::End);
        _stateLabel->SetText(stateText);
        AddChildTail(_stateLabel.GetPointer());
    }
}

void MenuItemView::Update()
{
    _nameLabel->SetPosition(_position.x + _nameX, _position.y + NAME_DY);
    if (_stateLabel)
        _stateLabel->SetPosition(_position.x + _width - 4 - _stateWidth, _position.y + STATE_DY);
    ViewContainer::Update();
}

void MenuItemView::Draw(GraphicsContext& graphicsContext)
{
    // The sheet slides in from the bottom, and an oam y past the screen wraps.
    if (!graphicsContext.IsVisible(GetBounds()))
        return;

    auto back = _materialColorScheme->GetColor(md::sys::color::surfaceContainerLow);
    if (IsFocused())
    {
        // The recents list's highlight: a rounded bar a tenth of the way to the text colour.
        back = RgbMixer::Lerp(back, _materialColorScheme->onSurface, 10, 100);
        u32 selectorRow = graphicsContext.GetPaletteManager().AllocRow(
            GradientPalette(back, back), _position.y, _position.y + HEIGHT);
        for (int dx = 0; dx < _width; dx += SELECTOR_WIDTH)
        {
            // the last sprite is pulled back to the edge, so the bar ends rounded
            auto oams = graphicsContext.GetOamManager().AllocOams(1);
            OamBuilder::OamWithSize<SELECTOR_WIDTH, 32>(
                    _position.x + std::min(dx, _width - SELECTOR_WIDTH), _position.y, _selectorVramOffset >> 7)
                .WithPalette16(selectorRow)
                .WithPriority(graphicsContext.GetPriority())
                .Build(oams[0]);
        }
    }

    // Faded when it cannot act, its own colour while a filter is on, plain
    // otherwise. Focus also takes the icon to the accent while the entry can
    // act, the same rule the icon buttons follow (see IconButtonView.h), on top
    // of the bar; a disabled entry keeps its faded icon. The name keeps its
    // colour, so an active filter still reads as on while focused.
    Rgb<8, 8, 8> tint = _materialColorScheme->onSurfaceVariant;
    Rgb<8, 8, 8> nameColor = _materialColorScheme->onSurface;
    if (!_enabled)
        tint = nameColor = _materialColorScheme->outline;
    else if (_active)
        tint = nameColor = _activeColor;
    if (_enabled && IsFocused())
        tint = _materialColorScheme->primary;

    _nameLabel->SetBackgroundColor(back);
    _nameLabel->SetForegroundColor(nameColor);
    if (_stateLabel)
    {
        _stateLabel->SetBackgroundColor(back);
        _stateLabel->SetForegroundColor(_enabled ? _materialColorScheme->onSurfaceVariant
            : _materialColorScheme->outline);
    }
    ViewContainer::Draw(graphicsContext);

    if (!_hasIcon)
        return;
    int iconY = _position.y + ICON_DY;
    u32 iconRow = graphicsContext.GetPaletteManager().AllocRow(
        GradientPalette(back, tint), iconY, iconY + ICON_SIZE);
    auto oams = graphicsContext.GetOamManager().AllocOams(1);
    OamBuilder::OamWithSize<ICON_SIZE, ICON_SIZE>(_position.x + ICON_DX, iconY, _iconVramOffset >> 7)
        .WithPalette16(iconRow)
        .WithPriority(graphicsContext.GetPriority())
        .Build(oams[0]);
}

bool MenuItemView::HandleInput(const InputProvider& inputProvider, FocusManager& focusManager)
{
    if (inputProvider.Triggered(InputKey::A))
    {
        _sheet->Activate(_index);
        return true;
    }
    // B goes up to the sheet
    return View::HandleInput(inputProvider, focusManager);
}

void MenuItemView::HandlePenDown(const Point& touchPoint, FocusManager& focusManager)
{
    _penDown = GetBounds().Contains(touchPoint);
}

void MenuItemView::HandlePenMove(const Point& touchPoint, FocusManager& focusManager)
{
    if (!GetBounds().Contains(touchPoint))
        _penDown = false;
}

void MenuItemView::HandlePenUp(const Point& lastTouchPoint, FocusManager& focusManager)
{
    // One tap runs the entry. A list row takes a first tap to select it, but a
    // menu is picked from, not browsed; the focus is only so the row lights up
    // for the frames the sheet takes to leave.
    if (_penDown && GetBounds().Contains(lastTouchPoint))
    {
        focusManager.Focus(SharedFromThis());
        _sheet->Activate(_index);
    }
    _penDown = false;
}

MenuBottomSheetView::MenuBottomSheetView(SharedPtr<MenuViewModel> viewModel,
    const MaterialColorScheme* materialColorScheme, const IFontRepository* fontRepository)
    : _viewModel(std::move(viewModel))
    , _materialColorScheme(materialColorScheme)
{
    _titleLabel = Label2DView::CreateShared(128, 16, 25, fontRepository->GetFont(FontType::Medium11));
    _titleLabel->SetText("菜单");
    AddChildTail(_titleLabel.GetPointer());

    _aboutButton = IconButton2DView::CreateShared(
        IconButtonView::Type::Standard,
        IconButtonView::State::NoToggle,
        md::sys::color::inverseOnSurface,
        materialColorScheme);
    _aboutButton->SetAction([] (IconButtonView*, void* arg)
    {
        ((MenuBottomSheetView*)arg)->_viewModel->ShowAbout();
    }, this);
    AddChildTail(_aboutButton.GetPointer());

    static_assert(std::size(kEntries) == ITEM_COUNT, "one entry per item");
    // the highlighted game can't change while the menu is open
    _isDsGame = _viewModel->IsDsGame();
    u32 newSaveSlot = _viewModel->GetNewSaveSlot();
    char newSaveText[16];
    mini_snprintf(newSaveText, sizeof(newSaveText), "存档%u", newSaveSlot);
    for (int i = 0; i < ITEM_COUNT; i++)
    {
        const char* stateText = i == ITEM_NEW_SAVE && newSaveSlot != 0 ? newSaveText
            : i == ITEM_LANGUAGE ? GetGameLanguageName(_viewModel->GetGameLanguage())
            : i == ITEM_COMPLETED_FILTER ? GetCompletedFilterName(_viewModel->GetCompletedFilter()) : nullptr;
        _items[i] = MenuItemView::CreateShared(this, i, CELL_WIDTH,
            kEntries[i].name, stateText, i == ITEM_COMPLETED_FILTER ? kCompletedGreen : kFavoriteRed,
            materialColorScheme, fontRepository,
            i == ITEM_COMPLETED_FILTER ? MenuItemView::Layout::MenuShortState : MenuItemView::Layout::Menu);
        if (IsShown(i))
            AddChildTail(_items[i].GetPointer());
    }
    _items[ITEM_NEW_SAVE]->SetEnabled(newSaveSlot != 0);
    _items[ITEM_LANGUAGE]->SetEnabled(_viewModel->CanPickGameLanguage());
}

void MenuBottomSheetView::InitVram(const VramContext& vramContext)
{
    BottomSheetView::InitVram(vramContext);

    const auto objVramManager = vramContext.GetObjVramManager();
    if (!objVramManager)
        return;
    static const unsigned int* const kTiles[ITEM_COUNT] =
        { recentIconTiles, smallHeartIconFilledTiles, statsIconTiles, trashIconTiles, plusIconTiles,
          languageIconTiles, heartIconTiles, checkIconTiles };
    static const u32 kTilesLength[ITEM_COUNT] =
        { recentIconTilesLen, smallHeartIconFilledTilesLen, statsIconTilesLen, trashIconTilesLen, plusIconTilesLen,
          languageIconTilesLen, heartIconTilesLen, checkIconTilesLen };
    _aboutButton->SetIconVramOffset(LoadSprite(*objVramManager, infoIconTiles, infoIconTilesLen));
    u32 selectorVramOffset = LoadSprite(*objVramManager, cheatSelectorTiles, cheatSelectorTilesLen);
    for (int i = 0; i < ITEM_COUNT; i++)
    {
        _items[i]->SetIconVramOffset(LoadSprite(*objVramManager, kTiles[i], kTilesLength[i]));
        _items[i]->SetSelectorVramOffset(selectorVramOffset);
    }
}

u32 MenuBottomSheetView::LoadSprite(IVramManager& vramManager, const unsigned int* tiles, u32 tilesLength) const
{
    u32 vramOffset = vramManager.Alloc(tilesLength);
    dma_ntrCopy32(3, tiles, vramManager.GetVramAddress(vramOffset), tilesLength);
    return vramOffset;
}

bool MenuBottomSheetView::IsShown(int index) const
{
    return _isDsGame || kEntries[index].row != kEntries[ITEM_NEW_SAVE].row;
}

int MenuBottomSheetView::GetRow(int index) const
{
    int row = kEntries[index].row;
    return !_isDsGame && row > kEntries[ITEM_NEW_SAVE].row ? row - 1 : row;
}

int MenuBottomSheetView::FindEntry(int row, int column) const
{
    for (int i = 0; i < ITEM_COUNT; i++)
    {
        if (IsShown(i) && GetRow(i) == row && kEntries[i].column == column)
            return i;
    }
    return -1;
}

void MenuBottomSheetView::Update()
{
    int y = _position.y;
    _titleLabel->SetPosition(TITLE_X, y + TITLE_Y);
    _aboutButton->SetPosition(ABOUT_BUTTON_X, y + ABOUT_BUTTON_Y);
    for (int i = 0; i < ITEM_COUNT; i++)
    {
        int x = ITEMS_X + kEntries[i].column * CELL_WIDTH;
        _items[i]->SetPosition(x, y + ROWS_Y + GetRow(i) * ROW_SPACING);
    }
    _items[ITEM_DELETE]->SetEnabled(_viewModel->CanDeleteSelected());
    _items[ITEM_FAVORITES_FILTER]->SetActive(_viewModel->IsFavoritesFilterEnabled());
    _items[ITEM_COMPLETED_FILTER]->SetActive(_viewModel->GetCompletedFilter() != CompletedFilter::All);
    BottomSheetView::Update();
}

void MenuBottomSheetView::Draw(GraphicsContext& graphicsContext)
{
    graphicsContext.SetClipArea(GetBounds());
    u32 oldPrio = graphicsContext.SetPriority(1);
    {
        _titleLabel->SetBackgroundColor(_materialColorScheme->GetColor(md::sys::color::surfaceContainerLow));
        _titleLabel->SetForegroundColor(_materialColorScheme->onSurface);
        BottomSheetView::Draw(graphicsContext);
    }
    graphicsContext.SetPriority(oldPrio);
    graphicsContext.ResetClipArea();
}

bool MenuBottomSheetView::HandleInput(const InputProvider& inputProvider, FocusManager& focusManager)
{
    if (inputProvider.Triggered(InputKey::B))
    {
        _viewModel->Close();
        return true;
    }
    return false;
}

SharedPtr<View> MenuBottomSheetView::MoveFocus(const SharedPtr<View>& currentFocus,
    FocusMoveDirection direction, View* source)
{
    if (currentFocus.GetPointer() == _aboutButton.GetPointer())
    {
        if (direction == FocusMoveDirection::Down)
            return _items[ITEM_FAVORITES];
        return nullptr;
    }
    int idx = -1;
    for (int i = 0; i < ITEM_COUNT; i++)
    {
        if (currentFocus.GetPointer() == _items[i].GetPointer())
            idx = i;
    }
    if (idx < 0)
        return nullptr;

    int row = GetRow(idx);
    int column = kEntries[idx].column;
    int target = -1;
    switch (direction)
    {
        case FocusMoveDirection::Left:
        case FocusMoveDirection::Right:
            target = FindEntry(row, direction == FocusMoveDirection::Left ? 0 : 1);
            break;
        case FocusMoveDirection::Up:
            if (row == 0)
                return _aboutButton;
            target = FindEntry(row - 1, column);
            break;
        case FocusMoveDirection::Down:
            target = FindEntry(row + 1, column);
            break;
    }
    return target >= 0 && target != idx ? _items[target] : nullptr;
}

void MenuBottomSheetView::SetGraphics(const IconButton2DView::VramToken& iconButtonVramToken)
{
    _aboutButton->SetGraphics(iconButtonVramToken);
}

void MenuBottomSheetView::Focus(FocusManager& focusManager)
{
    focusManager.Focus(_items[ITEM_RECENTS]);
}

void MenuBottomSheetView::Activate(int index)
{
    switch (index)
    {
        case ITEM_RECENTS:
            _viewModel->ShowRecents();
            break;
        case ITEM_FAVORITES:
            _viewModel->ShowFavorites();
            break;
        case ITEM_STATISTICS:
            _viewModel->ShowStatistics();
            break;
        case ITEM_DELETE:
            // faded on a folder and inert with it: the controller checks too
            _viewModel->RequestDeleteSelected();
            break;
        case ITEM_NEW_SAVE:
            // faded and inert without a free save: the view model checks
            _viewModel->StartNewSave();
            break;
        case ITEM_LANGUAGE:
            // faded and inert while there is no language to pick: the view model checks
            _viewModel->PickNextGameLanguage();
            _items[ITEM_LANGUAGE]->SetStateText(GetGameLanguageName(_viewModel->GetGameLanguage()));
            break;
        case ITEM_FAVORITES_FILTER:
            // the filters apply when the menu closes, see MenuViewModel::Close
            _viewModel->ToggleFavoritesFilter();
            break;
        case ITEM_COMPLETED_FILTER:
            _viewModel->PickNextCompletedFilter();
            _items[ITEM_COMPLETED_FILTER]->SetStateText(GetCompletedFilterName(_viewModel->GetCompletedFilter()));
            break;
    }
}

void MenuBottomSheetView::Close()
{
    _viewModel->Close();
}
