/* lynxui: Widget declarations
 * Author(s): ooferdww */

#pragma once

#include "lynxui_types.hpp"
#include "lynxui_draw.hpp"
#include <functional>
#include <string>
#include <vector>

namespace lynxui {

enum class WidgetType {
    Label,
    Button,
    CheckBox,
    TextInput,
    StepInput,
    ListBox,
    LogView,
    Slider,
	ProgressBar,
    Separator,
    ComboBox,
    MenuBar,
    TabBar,
    CollapsingHeader,
    Table,
    Custom
};

struct TextInputState {
    std::string buffer;
    size_t caret = 0;
    size_t selAnchor = 0;
    bool draggingSelection = false;
    bool digitsOnly = false;
    bool decimalOnly = false;
    std::vector<std::string> history;
    int historyIndex = -1;

    std::function<bool(uint32_t codepoint, TextInputState& state)> on_char_filter;
    std::function<void(const std::string& text)> on_change;
    std::function<void(const std::string& text)> on_submit;

    void ClampCaret() {
        if (caret > buffer.size()) caret = buffer.size();
        if (selAnchor > buffer.size()) selAnchor = buffer.size();
    }

    bool HasSelection() const {
        return caret != selAnchor;
    }

    size_t SelStart() const {
        return (caret < selAnchor) ? caret : selAnchor;
    }

    size_t SelEnd() const {
        return (caret > selAnchor) ? caret : selAnchor;
    }

    void ClearSelection() {
        selAnchor = caret;
    }

    void SelectAll() {
        selAnchor = 0;
        caret = buffer.size();
    }

    bool DeleteSelection() {
        ClampCaret();
        if (!HasSelection()) return false;
        size_t s = SelStart();
        size_t e = SelEnd();
        buffer.erase(s, e - s);
        caret = s;
        selAnchor = s;
        return true;
    }
};

enum class StepDataType {
    Int = 0,
    Float
};

struct StepInputState {
    StepDataType dataType = StepDataType::Int;
    double step = 1.0;
    int precision = 2;
    bool hasMin = false;
    bool hasMax = false;
    double minVal = 0.0;
    double maxVal = 0.0;
    int buttonWidth = 22;
    int hoveredPart = 0; // 0: none, 1: minus, 2: plus
    int pressedPart = 0; // 0: none, 1: minus, 2: plus
    bool repeating = false;
    int repeatDir = 0; // -1: minus, +1: plus, 0: none
    double holdElapsedSec = 0.0;
    double repeatAccumSec = 0.0;
};

struct TableColumn {
    std::string header;
    int fixedWidth = 0; // 0: stretch equally across remaining width
};

struct TableCell {
    std::string text;
    Color color = {230, 232, 238, 255};
    bool hasCustomColor = false;
};

struct ListBoxState {
    int totalRows = 0;
    int currentRow = 0;
    int selStart = -1;
    int selEnd = -1;
    bool shiftSelecting = false;

    bool showHeader = true;
    bool showIndexColumn = true;
    std::string indexHeader = "#";
    std::string contentHeader = "Item";

    int scrollRow = 0;
    int rowPaddingY = 3;
    int headerPaddingY = 4;
    int colPaddingX = 6;
    int minIndexColWidth = 52;
    int indexColWidth = 52;
    int rowHeight = 20;
    int headerHeight = 22;

    // scrollbar configuration and state
    bool scrollbarVisible = true;
    int scrollbarWidth = 12;
    int scrollbarMinThumbHeight = 18;
    int scrollbarPadding = 2;
    int scrollbarWheelScrollRows = 3;
    Color scrollbarTrackColor = {28, 30, 38, 255};
    Color scrollbarBorderColor = {55, 60, 72, 255};
    Color scrollbarThumbColor = {78, 86, 104, 255};
    Color scrollbarThumbDragColor = {105, 165, 245, 255};
    bool draggingScrollbar = false;
    int dragGrabOffsetY = 0;

    bool autoColumnWidth = true;
    bool followCurrent = true;
    bool invertWheelScrub = false;

    // optional multi-column mode (when not empty, overrides index/content columns)
    std::vector<TableColumn> columns;
    std::function<TableCell(int row, int col)> get_cell;

    std::function<std::string(int row)> get_row_text;
    std::function<void(int row)> on_select_row;
    std::function<void(int delta)> on_wheel_action;
    std::function<void(int selMin, int selMax)> on_range_selected;
    std::function<void()> on_paste_requested;
};

struct LogViewState {
    std::vector<std::string> lines;
    std::string emptyPlaceholder = "Idle...";
    int scrollLine = 0;
    int lineHeight = 16;
    int paddingX = 6;
    int paddingY = 4;
    bool selectable = false;
    bool draggingSelection = false;
    int selAnchorLine = -1;
    size_t selAnchorCol = 0;
    int selCaretLine = -1;
    size_t selCaretCol = 0;
    bool scrollbarVisible = true;
    int scrollbarWidth = 10;
    int scrollbarMinThumbHeight = 24;
    int scrollbarPadding = 2;
    int wheelScrollLines = 3;
    bool draggingScrollbar = false;
    int dragGrabOffsetY = 0;
};

struct SliderState {
    int minVal = 0;
    int maxVal = 100;
    int value = 0;
    bool dragging = false;
    std::string valueSuffix;
    std::function<void(int value)> on_change;
};

struct TableState {
    std::vector<TableColumn> columns;
    std::vector<std::vector<TableCell>> rows;
    int headerHeight = 22;
    int rowHeight = 21;
};

struct ComboBoxState {
    std::vector<std::string> items;
    int selectedIndex = 0;
    bool open = false;
    int hoveredItem = -1;
    int itemHeight = 22;
    int maxVisibleItems = 8;
    int scrollOffset = 0;
    std::function<void(int index, const std::string& value)> on_select;
};

struct MenuEntry {
    std::string label;
    std::string shortcut;
    bool separator = false;
    std::function<void()> on_action;
};

struct TopMenu {
    std::string title;
    Rect headerRect{};
    std::vector<MenuEntry> entries;
	int popupWidth = 200;
};

struct MenuBarState {
    std::vector<TopMenu> menus;
    int openMenuIndex = -1;
    int hoveredMenuIndex = -1;
    int hoveredItemIndex = -1;
    int itemHeight = 24;
};

struct TabItem {
    std::string title;
    Rect tabRect{};
    std::vector<int> childWidgetIds;
};

struct TabBarState {
    std::vector<TabItem> tabs;
    int selectedIndex = 0;
    int hoveredIndex = -1;
    int tabPaddingX = 14;
    int tabGap = 3;
    std::function<void(int index)> on_tab_change;
};

struct Widget {
    int id = 0;
    WidgetType type = WidgetType::Label;
    Rect rect{};

    bool autoWidth = false;
    bool autoHeight = false;
    int paddingX = 7;
    int paddingY = 3;
    int minWidth = 0;
    int minHeight = 0;

    bool visible = true;
    bool enabled = true;
    int parentTabBarId = 0;
    int parentTabIndex = -1;
    bool hovered = false;
    bool pressed = false;
    bool focused = false;

    float fontScale = 0.0f;
    Color textColor = {225, 225, 230, 255};
    bool hasCustomTextColor = false;

    std::string text;
    bool checked = false;
    bool collapsed = false;
	float progress = 0.0f;

    TextInputState input;
    StepInputState stepInput;
    ListBoxState listBox;
    LogViewState logView;
    SliderState slider;
    TableState table;
    ComboBoxState combo;
    MenuBarState menuBar;
    TabBarState tabBar;

    std::function<void(int widgetId)> on_click;
    std::function<void(int widgetId, bool state)> on_toggle;
    std::function<void(const Widget&, SoftwareCanvas&, TextPainter&, const Rect& clip)> on_custom_draw;
};

} // namespace lynxui