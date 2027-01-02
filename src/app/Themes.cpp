#include "Themes.h"

#include "BaseStyle.h"
#include "FileViews.h"

#include <QApplication>
#include <QColor>
#include <QFontDatabase>
#include <QPalette>
#include <QStyleHints>
#include <QWidget>

#include <algorithm>
#include <optional>

namespace themes {

const Theme* find(const QString& key)
{
    for (const Theme& t : all())
        if (t.key == key) return &t;
    return nullptr;
}

QStringList groups() { return {QStringLiteral("Screening Room"), QStringLiteral("Dark Themes"), QStringLiteral("Light Themes")}; }

QString fixedFamily()
{
    static const QString family = [] {
        const QStringList all = QFontDatabase::families();
        for (const QString& f : {QStringLiteral("Cascadia Mono"), QStringLiteral("Consolas")})
            if (all.contains(f)) return f;
        return QFontDatabase::systemFont(QFontDatabase::FixedFont).family();
    }();
    return family;
}

bool systemIsDark()
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    return QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark;
#else
    return false;
#endif
}

const Theme& forChoice(const QString& key)
{
    if (const Theme* t = find(key)) return *t;
    return *find(systemIsDark() ? QStringLiteral("dark") : QStringLiteral("light"));
}

static bool isLight(const QString& color)
{
    const QColor c(color);
    return 0.299 * c.red() + 0.587 * c.green() + 0.114 * c.blue() > 150;
}

// The accent under the pointer: a step away from the letters on it, so that they get easier to read, not harder (a
// lighter blue under white letters had a contrast of 2.5 to 1).
static QString accentHover(const Theme& t)
{
    const QColor a(t.c("accent"));
    const int to = isLight(t.c("accent_text")) ? 0 : 255;
    const auto step = [to](int v) { return int(v + (to - v) * 0.14 + 0.5); };
    return QColor(step(a.red()), step(a.green()), step(a.blue())).name();
}

static QString styleSheet(const Theme& t)
{
    const QString tick = isLight(t.c("accent_text")) ? QStringLiteral(":/check.svg") : QStringLiteral(":/check_dark.svg");
    QString s = QStringLiteral(R"(
QWidget { font-family: "@letters"; font-size: 10pt; }
QMainWindow, QWidget#root { background: @bg; }
QMenuBar { background: @card; padding: 0; margin: 0; spacing: 0; }
QMenuBar::item { padding: 4px 8px; margin: 0; border-radius: 0; background: transparent; }
QMenuBar::item:selected { background: @track; }
QMenu { background: @card; border: 1px solid @border; border-radius: 8px; padding: 5px; }
QMenu::item { padding: 6px 28px 6px 26px; border-radius: 5px; color: @text; }
QMenu::item:selected { background: @accent; color: @accent_text; }
QMenu::item:disabled { color: @muted; }
QMenu::separator { height: 1px; background: @border; margin: 4px 8px; }
/* A menu with icons (BaseStyle.cpp says which): the icon, a gap, the words; without: room for the check marks. */
QMenu[icons="true"]::item { padding-left: 18px; }
QMenu::icon { left: 10px; }
/* What can be ticked is a check box, as everywhere else; one of several (a theme, a unit) has a tick where it is chosen. */
QMenu::indicator { width: 14px; height: 14px; left: 8px; }
QMenu::indicator:non-exclusive { border: 1px solid @muted; border-radius: 3px; background: @input; width: 12px; height: 12px; }
QMenu::indicator:non-exclusive:checked { background: @accent; border-color: @accent; image: url(@tick); }
QMenu::indicator:non-exclusive:selected { border-color: @accent_text; }
QMenu::indicator:exclusive:checked { image: url(@mark); }
QMenu::indicator:exclusive:checked:selected { image: url(@tick); }
QMenu::right-arrow { image: url(@right); width: 12px; height: 12px; right: 6px; }
QMenu::right-arrow:selected { image: url(@open); }
/* A question or a message: what it is about first, larger; then the rest. */
QMessageBox, QInputDialog, QDialog#ask { background: @card; }
QDialog#ask QLabel[heading="true"] { font-size: 12pt; font-weight: 600; }
QMessageBox QLabel, QInputDialog QLabel { background: transparent; }
QMessageBox QLabel#qt_msgbox_label, QMessageBox QLabel#qt_msgbox_informativelabel { min-width: 400px; }
QMessageBox QLabel#qt_msgbox_label[heading="true"] { font-size: 12pt; font-weight: 600; }
QInputDialog QLineEdit { min-width: 380px; }
QFrame#header, QFrame#bottomBar { background: @card; border: none; }
QFrame#header { border-bottom: 1px solid @border; }
QFrame#bottomBar { border-top: 1px solid @border; }
/* The list of jobs (JobsView.cpp paints its box and its shadow). */
QFrame#jobsView, QFrame#jobsBox, QWidget#jobsSheet, QWidget#jobRow, QFrame#bottomBar[round="true"] { background: transparent; border: none; }
QFrame#bottomBar[round="true"] { border-top: 1px solid @border; }
QLabel#jobsTitle { font-size: 11pt; font-weight: 600; background: transparent; }
QFrame#jobsBox QLabel { background: transparent; }
QPushButton#jobDo, QPushButton#jobsPauseAll { padding-top: 4px; padding-bottom: 4px; }
QFrame#card { background: @card; border: 1px solid @border; border-radius: 8px; }
QFrame#card[held="true"] { border: 1px solid @accent; }
QFrame#card[over="true"] { border-color: @muted; }   /* the list of cards, lying over them */
QFrame#card QLabel, QFrame#card QCheckBox, QFrame#card QRadioButton { background: transparent; }
QLabel#appTitle { font-size: 13pt; font-weight: 600; }
QLabel#cardTitle { color: @muted; font-size: 8.5pt; font-weight: 700; letter-spacing: 0.6px; }
QLabel#muted { color: @muted; }
QLabel#value { font-weight: 600; }
QLineEdit, QSpinBox, QDateTimeEdit, QComboBox, QKeySequenceEdit QLineEdit {
    background: @input; border: 1px solid @border; border-radius: 6px; padding: 5px 8px; }   /* as high as a button */
QLineEdit:focus, QSpinBox:focus, QDateTimeEdit:focus, QComboBox:focus { border: 1px solid @accent; }
QFrame#tagsEdit { background: @input; border: 1px solid @border; border-radius: 6px; }
QFrame#tagsEdit[focus="true"] { border: 1px solid @accent; }
QFrame#tagsEdit:disabled { background: transparent; }
QFrame#tagsEdit QLineEdit { background: transparent; border: none; padding: 2px 0; }
QFrame#tagChip { background: @soft; border: none; border-radius: 11px; }
QFrame#tagChip QLabel { background: transparent; }
QFrame#tagChip QToolButton { border: none; background: transparent; padding: 0; }
QLineEdit[tone="err"], QLineEdit[tone="err"]:focus { border: 1px solid @err; }
QLineEdit[wrong="true"], QPlainTextEdit[wrong="true"] { border: 1px solid @err; }
QLineEdit:disabled, QSpinBox:disabled, QDoubleSpinBox:disabled, QDateTimeEdit:disabled, QComboBox:disabled,
QLabel:disabled, QCheckBox:disabled, QRadioButton:disabled { color: @muted; }
QComboBox:disabled { background: transparent; }
/* Lists open below their box: Fusion puts the chosen item over the box, a drop up for the last item. */
QComboBox { combobox-popup: 0; }
QComboBox::drop-down { border: none; width: 22px; }
QComboBox::down-arrow { image: url(@down); width: 12px; height: 12px; }
/* Date and time boxes (QDateEdit, QTimeEdit) are styled with the number boxes, arrows and buttons too. */
QSpinBox::up-arrow, QDateTimeEdit::up-arrow { image: url(@up); width: 10px; height: 10px; }
QSpinBox::down-arrow, QDateTimeEdit::down-arrow { image: url(@down); width: 10px; height: 10px; }
QSpinBox::up-arrow:disabled, QSpinBox::down-arrow:disabled, QDateTimeEdit::up-arrow:disabled, QDateTimeEdit::down-arrow:disabled { image: none; }
QRadioButton::indicator { width: 12px; height: 12px; border: 2px solid @muted; border-radius: 8px; background: @input; }
QRadioButton::indicator:hover { border-color: @accent; }
QRadioButton::indicator:checked { width: 6px; height: 6px; border: 5px solid @accent; background: @accent_text; }
QRadioButton::indicator:disabled { border-color: @border; background: @track; }
QRadioButton::indicator:checked:disabled { border: 5px solid @muted; background: @input; }
QComboBox QAbstractItemView { background: @card; border: 1px solid @border; selection-background-color: @accent;
    selection-color: @accent_text; }
QSpinBox::up-button, QSpinBox::down-button, QDateTimeEdit::up-button, QDateTimeEdit::down-button { width: 16px; border: none; }
QPushButton, QToolButton#tool { background: @card; border: 1px solid @border; border-radius: 6px; padding: 6px 14px; }
QPushButton:hover, QToolButton#tool:hover { border-color: @accent; }
QPushButton:disabled, QToolButton#tool:disabled { background: transparent; color: @muted; border-color: @border; }
QToolButton#tool { padding: 4px 14px 5px 14px; }
/* Buttons with a menu have the arrow of the drop-downs, at the same place. */
QToolButton::menu-indicator, QPushButton::menu-indicator { image: url(@down); width: 12px; height: 12px;
    subcontrol-origin: border; subcontrol-position: right center; right: 6px; }
QToolButton#tool[popupMode="1"], QToolButton#tool[popupMode="2"] { padding-left: 8px; padding-right: 26px; }
QPushButton#primary { background: @accent; color: @accent_text; border: none; font-weight: 600; padding: 7px 22px; }
QPushButton#primary:hover { background: @accent_hover; }
QPushButton#primary:disabled { background: transparent; color: @muted; border: 1px solid @border; padding: 6px 21px; }   /* as all that are off */
/* In the two rows of buttons of a narrow card (Docker's ButtonRows) there is less room around the words. */
QPushButton[tight="true"] { padding-left: 10px; padding-right: 10px; }
QPushButton#primary[tight="true"] { padding: 7px 12px; }
QPushButton#primary[tight="true"]:disabled { padding: 6px 11px; }
QPushButton#record { background: @err_bg; color: @err; border: 1px solid @err; font-weight: 600; padding: 6px 18px; }   /* (as high as the others) */
QPushButton#record:disabled { background: transparent; color: @muted; border-color: @border; }
QToolButton#link { border: none; color: @accent; padding: 2px 0; background: transparent; }
/* The header's flat button that folds the sidebar: no taller than the header's text, so the header doesn't grow. */
QToolButton#headerButton { border: none; border-radius: 5px; padding: 2px 6px; background: transparent; color: @text; }
QToolButton#headerButton:hover, QToolButton#headerButton:pressed { background: @track; }
QToolButton#headerButton:disabled { color: @muted; }
QToolButton#cardMore { border: none; border-radius: 5px; padding: 0; background: transparent; }
QToolButton#cardMore:hover, QToolButton#cardMore:pressed { background: @track; }
/* The Files page's path: a box like a text box, each folder a flat button in it. */
QFrame#pathBar { background: @input; border: 1px solid @border; border-radius: 6px; }
QToolButton#crumb { border: none; border-radius: 4px; padding: 3px 6px; background: transparent; color: @text; }
QToolButton#crumb:hover, QToolButton#crumb:pressed { background: @track; }
QToolButton#crumb[current="true"] { font-weight: 600; }
QToolButton#crumb::menu-indicator { image: none; width: 0; }
QLineEdit#pathEdit { border: none; background: transparent; }
QToolButton#link:disabled { color: @muted; }
QToolButton#link::menu-indicator { image: none; width: 0; }
QPlainTextEdit { background: @log_bg; border: 1px solid @border; border-radius: 6px;
    font-family: @fixed; font-size: 9pt; padding: 4px; }
QPlainTextEdit[words="true"] { font-family: "@family"; font-size: @sizept; }
QPlainTextEdit#detailsText { background: @input; padding: 1px 4px; }
QTextEdit#activity { background: @log_bg; border: 1px solid @border; border-radius: 6px;
    font-family: @fixed; font-size: 9pt; padding: 4px; }
QAbstractScrollArea#changedLines { background: @log_bg; border: 1px solid @border; border-radius: 6px; }
QTableView { background: @input; alternate-background-color: @log_bg; border: 1px solid @border; border-radius: 6px;
    gridline-color: @border; selection-background-color: @chosen; selection-color: @text; outline: none; }   /* (as the Files page's rows) */
QTableView::item { padding: 2px 6px; }
/* A list whose rows have drop-downs in them (ChannelChecksDialog.cpp): as the tables. */
QFrame#checksList { background: @input; border: 1px solid @border; border-radius: 6px; }
QScrollArea#checksArea, QWidget#checksRows, QFrame#checksList QLabel { background: transparent; }
QLabel#listHead { color: @muted; font-weight: 600; }
QTreeView { background: @input; border: 1px solid @border; border-radius: 6px; outline: none; }
QTreeView::item { padding: 2px 6px; }
/* A list that was reached with the Tab key (BaseStyle.cpp says so). */
QTableView[keys="true"], QListView[keys="true"], QTreeView[keys="true"] { border-color: @accent; }
QHeaderView::section { background: transparent; color: @muted; border: none;
    padding: 5px 9px 5px 10px; font-weight: 600; }
/* The sort arrow is painted beside its heading's words by the list itself (ListTable.cpp): the style's own would cover
   the headings that are aligned to the right, or sit far away above them. */
QHeaderView::up-arrow, QHeaderView::down-arrow { image: none; width: 0; height: 0; }
/* The line under the headings is the header's own, so it reaches past the last column too. */
QHeaderView { background: @card; border: none; border-bottom: 1px solid @border; border-top-left-radius: 5px; border-top-right-radius: 5px; }
QTableCornerButton::section { background: @card; border: none; }
QWidget#headEnd { background: @card; border: none; border-bottom: 1px solid @border; border-top-right-radius: 5px; }
QLabel#pill { border-radius: 11px; padding: 3px 12px; font-weight: 600; }
/* A state that something can be done about: "Restart Needed". */
QPushButton#pill { background: @warn_bg; color: @warn; border: 1px solid @warn_bg; border-radius: 6px; font-weight: 600; padding: 6px 14px; }
QPushButton#pill:hover { border-color: @warn; }
QPushButton#pill[tone="err"] { background: @err_bg; color: @err; border-color: @err_bg; }
QPushButton#pill[tone="err"]:hover { border-color: @err; }
QPushButton#pill[tone="idle"] { background: @track; color: @text; border-color: @track; }
QPushButton#pill[tone="idle"]:hover { border-color: @accent; }
QLabel#smallPill { border-radius: 9px; padding: 1px 9px; font-size: 9pt; }
QLabel#pill[tone="ok"], QLabel#smallPill[tone="ok"] { color: @ok; background: @ok_bg; }
QLabel#pill[tone="warn"], QLabel#smallPill[tone="warn"] { color: @warn; background: @warn_bg; }
QLabel#pill[tone="err"], QLabel#smallPill[tone="err"] { color: @err; background: @err_bg; }
QLabel#pill[tone="idle"], QLabel#smallPill[tone="idle"] { color: @muted; background: @track; }
QLabel#pill[tone="busy"], QLabel#smallPill[tone="busy"] { color: @accent; background: @faint_accent; }
QLabel#checkLine { background: transparent; }
QLabel#checkLine[tone="ok"] { color: @ok; }
QLabel#checkLine[tone="warn"] { color: @warn; }
QLabel[tone="ok"] { color: @ok; }
QLabel[tone="accent"] { color: @accent; }
QLabel[tone="err"] { color: @err; }
QLabel[tone="warn"] { color: @warn; }
/* The scroll area, its viewport and what scrolls in it are see-through; not its scroll bars (a plain
   "QScrollArea > QWidget > QWidget" also hit them, and they lost their look: heavy black bars, 2026-12-20). */
QScrollArea { background: transparent; border: none; }
QScrollArea > QWidget#qt_scrollarea_viewport, QScrollArea > QWidget#qt_scrollarea_viewport > QWidget { background: transparent; border: none; }
QCheckBox, QRadioButton { spacing: 8px; }
QCheckBox::indicator { width: 16px; height: 16px; border: 1px solid @muted; border-radius: 4px; background: @input; }
QHeaderView QCheckBox::indicator { width: 14px; height: 14px; }
QCheckBox::indicator:hover { border-color: @accent; }
QCheckBox::indicator:checked { background: @accent; border-color: @accent; image: url(@tick); }
QCheckBox::indicator:indeterminate { background: @accent; border-color: @accent; image: url(@dash); }
QCheckBox::indicator:disabled { background: @track; border-color: @border; }
QCheckBox::indicator:checked:disabled { background: @track; border-color: @border; image: url(@mark); }   /* (quieter than one that can be used) */
/* Sliders. The :disabled rules need the three rules above them: Fusion's own slider looks the same disabled. */
QSlider::groove:horizontal { height: 4px; background: @track; border-radius: 2px; }
QSlider::sub-page:horizontal { background: @accent; border-radius: 2px; }
QSlider::handle:horizontal { background: @text; width: 14px; height: 14px; margin: -5px 0; border-radius: 7px; }
QSlider::sub-page:horizontal:disabled { background: @track; }
QSlider::handle:horizontal:disabled { background: @muted; }
QToolTip { background: @card; color: @text; border: 1px solid @border; padding: 4px; }
QProgressBar { background: @track; border: none; border-radius: 4px; max-height: 8px; min-height: 8px; color: transparent; }
QProgressBar::chunk { background: @accent; border-radius: 4px; }
QProgressBar[tone="muted"]::chunk { background: @muted; }
QProgressBar[tone="ok"]::chunk { background: @ok; }
QListView { background: @input; border: 1px solid @border; border-radius: 6px; outline: none; }
QListView::item { border-radius: 4px; padding: 3px 4px; }
/* The chosen row as in the tables (without these the text took the selection's color with no background behind it,
   which was invisible in light themes: the server's list, 2026-12-20). Lists with their own drawing (channels,
   sidebar) paint over this. */
QListView::item:selected { background: @accent; color: @accent_text; }
QListWidget { selection-color: @text; }
QListWidget::item:selected { background: @chosen; color: @text; }   /* (as the tables' rows) */
QListView::item:hover:!selected { background: @track; }
QTabWidget::pane { border: 1px solid @border; border-radius: 6px; top: -1px; background: @card; padding: 10px; }
QTabBar::tab { background: transparent; color: @muted; padding: 7px 12px; border: none; border-bottom: 2px solid transparent; }
QTabBar::tab:selected { color: @text; border-bottom: 2px solid @accent; }
QTabBar::tab:hover { color: @text; }
/* More tabs than there is room for: two buttons at the right, as round and quiet as the others. */
QTabBar::scroller { width: 24px; }
QTabBar QToolButton { background: @card; border: 1px solid @border; border-radius: 6px; margin: 4px 1px; padding: 0; }
QTabBar QToolButton:hover { background: @faint; }
QTabBar QToolButton::right-arrow { image: url(@right); width: 12px; height: 12px; }
QTabBar QToolButton::left-arrow { image: url(@left); width: 12px; height: 12px; }
QTabBar QToolButton::right-arrow:disabled, QTabBar QToolButton::left-arrow:disabled { image: none; }
QTabWidget > QWidget > QWidget QLabel, QTabWidget QCheckBox { background: transparent; }
QLabel#banner { background: @warn_bg; color: @warn; border: 1px solid @warn_border; border-radius: 6px; padding: 6px 10px; }
QLabel#emptyText { color: @muted; font-size: 11pt; background: transparent; }
QListWidget#sidebar { background: @card; border: none; border-right: 1px solid @border; border-radius: 0; padding: 8px 0; }
QFrame#dropSpot { background: transparent; border: none; }
/* The Files page: its lists have no frame of their own, they are the page. */
QFrame#fileTop { background: @card; border: none; }
QFrame#fileUnder, QFrame#fileLine { background: @border; border: none; }
QSplitter#filesSplit::handle { background: @border; }
QWidget#fileLeft[quiet="true"] { background: @card; }
QListWidget#places, QListWidget#lineList { background: transparent; border: none; border-radius: 0; }
QTableView#files, QListView#fileGrid, QListView#fileColumn { background: @bg; border: none; border-radius: 0; }
QTableView#files { selection-background-color: transparent; selection-color: @text; }
QTableView#files QHeaderView, QTableView#files QHeaderView::section { background: @bg; border: none; font-weight: 400; }
QListView#fileColumn { border-right: 1px solid @border; }
QTabBar#fileTabs::tab { background: transparent; color: @muted; border: none; border-top-left-radius: 9px; border-top-right-radius: 9px;
    padding: 9px 6px 9px 12px; margin-right: 3px; }
QTabBar#fileTabs::tab:selected { background: @bg; color: @text; }
QTabBar#fileTabs::tab:hover:!selected { background: @faint; }
QStackedWidget#terminals { background: @log_bg; border-bottom-left-radius: 7px; border-bottom-right-radius: 7px; }
QTabBar#fileTabs[over="terminal"]::tab:selected { background: @log_bg; }
QToolButton#fileTool, QToolButton#tabClose { border: none; border-radius: 7px; padding: 6px; background: transparent; color: @text; }
QToolButton#tabClose { padding: 4px; border-radius: 5px; }
QToolButton#fileTool:hover, QToolButton#fileTool:pressed, QToolButton#tabClose:hover { background: @track; }
QToolButton#fileTool:checked { background: @soft; }
QToolButton#fileTool[arrow="true"] { padding-right: 24px; }
QToolButton#crumb[arrow="true"] { color: @muted; padding: 3px 1px; }
QToolButton#fileTool:disabled { color: @muted; }
QToolButton#fileTool[danger="true"] { color: @err; }
QToolButton#fileTool[danger="true"]:disabled { color: @muted; }
QToolButton#primary { background: @accent; color: @accent_text; border: none; border-radius: 7px; font-weight: 600; padding: 7px 14px; }
QToolButton#primary:hover { background: @accent_hover; }
QToolButton#primary[popupMode="1"] { padding-right: 32px; }
QToolButton#primary[popupMode="2"] { padding-right: 26px; }
QToolButton#primary::menu-indicator { image: url(@menuarrow); }
QToolButton#primary::menu-button { border: none; border-left: 1px solid @accent_hover; border-top-right-radius: 7px; border-bottom-right-radius: 7px; width: 22px; }
QToolButton#primary::menu-button:hover { background: @accent_hover; }
QToolButton#primary:disabled { background: @track; color: @muted; }
QWidget#fileRow QToolButton#primary, QWidget#fileRow QToolButton#tool { border-radius: 7px; padding: 6px 14px; }
QWidget#fileRow QToolButton#primary { border: 1px solid @accent; }
QWidget#fileRow QToolButton#primary:hover { border-color: @accent_hover; }
QWidget#fileRow QToolButton#primary:disabled { border-color: @track; }
QFrame#viewSwitch { background: transparent; border: 1px solid @border; border-radius: 9px; }
QFrame#viewSwitch QToolButton#fileTool { padding: 5px; }
QLineEdit#fileSearch { border-radius: 8px; padding: 7px 8px 7px 4px; }
QLineEdit#goField, QLineEdit#goField:focus { border: none; background: transparent; padding: 0; font-size: 11.6pt; }
QListView#goList { background: transparent; border: none; }
QLabel#goWords { color: @muted; background: transparent; }
QLabel#goWords:disabled, QLabel#keyHint:disabled { color: @unusable; }
/* A name typed in the list (RenameInList), and what is wrong with it */
QLineEdit#renameField { border: 1px solid @accent; border-radius: 5px; padding: 0 6px; }
QLineEdit#renameField[tone="err"] { border-color: @err; }
QLabel#renameProblem { color: @err; background: @card; border: 1px solid @err; border-radius: 5px; padding: 5px 9px; }
QLabel#keyHint { color: @muted; background: @card; border: 1px solid @border; border-radius: 4px; padding: 0 5px; font-size: 8.5pt; }
QFrame#pathBar { border-radius: 8px; }
QFrame#pathBar[quiet="true"] { background: transparent; border: none; }
QFrame#pathBar[quiet="true"] QToolButton#crumb { color: @muted; font-size: 9pt; font-weight: 400; padding: 0 1px; }
QFrame#pathBar[quiet="true"] QToolButton#crumb:hover { color: @text; background: transparent; }
QLabel#folderTitle { font-size: 16pt; font-weight: 700; background: transparent; }
QLabel#detailsName { font-size: 13pt; font-weight: 600; }
QLabel#chip { background: @track; color: @muted; border-radius: 10px; padding: 2px 10px; font-size: 9pt; }
QFrame#chosenBar QLabel { background: transparent; }
/* What came of a click (Bubble.cpp paints the bubble itself). */
QFrame#bubble { background: transparent; border: none; }
QLabel#bubbleText { background: transparent; color: @text; }
QLabel#bubbleText[tone="err"] { color: @err; }
QFrame#pathBar[bad="true"], QLineEdit[bad="true"] { border: 1px solid @err; }
/* Thin scroll bars without arrows, everywhere. */
QScrollBar:vertical { width: 12px; background: transparent; border: none; margin: 0; }
QScrollBar:horizontal { height: 12px; background: transparent; border: none; margin: 0; }
QScrollBar::handle { background: @scroll; border-radius: 3px; margin: 3px; }
QScrollBar::handle:vertical { min-height: 36px; }
QScrollBar::handle:disabled { background: transparent; }
QScrollBar::handle:horizontal { min-width: 36px; }
QScrollBar::handle:hover, QScrollBar::handle:pressed { background: @muted; }
QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; border: none; background: none; }
QScrollBar::add-page, QScrollBar::sub-page { background: none; }
QAbstractScrollArea::corner { background: transparent; border: none; }
QFrame#fileActivity { background: @card; border: none; border-top: 1px solid @border; }
/* The guide */
QScrollArea#guideScroll, QWidget#guideIn { background: transparent; border: none; }
QFrame#guideSide { background: transparent; border: none; border-right: 1px solid @border; }
QFrame#guideBar { background: transparent; border: none; border-bottom: 1px solid transparent; }
QFrame#guideBar[line="true"] { border-bottom: 1px solid @border; }
QFrame#ruleList { background: @input; border: 1px solid @border; border-radius: 6px; }
QLabel#ruleHead { color: @muted; font-weight: 600; padding: 7px 0 4px 0; }
QFrame#vpnFrame { background: transparent; border: 1px solid @border; border-radius: 8px; }
QFrame#vpnRail { background: transparent; border: none; border-right: 1px solid @border; }
QListView#posters, QListView#savedCommands { background: transparent; border: none; border-radius: 0; }
QToolButton#posterArrow { background: @card; border: 1px solid @border; border-radius: 17px; padding: 0; }
QToolButton#posterArrow:hover { border-color: @accent; }
QLabel#mediaTitle { font-size: 17pt; font-weight: 600; background: transparent; }
QLabel#quickCode { font-size: 24pt; font-weight: 700; letter-spacing: 5px; background: transparent; }
QListWidget#jellyMenu { background: transparent; border: none; border-radius: 0; }
QListWidget#jellyMenu::item { border-radius: 6px; padding: 0 9px; color: @text; }
QListWidget#jellyMenu::item:disabled { color: @muted; background: transparent; }
QListWidget#jellyMenu::item:hover:!disabled:!selected { background: @faint; }
QListWidget#jellyMenu::item:selected { background: @accent; color: @accent_text; }
QLabel#vpnState { font-size: 14pt; font-weight: 600; background: transparent; }
QLabel#guideTitle { font-size: 21pt; font-weight: 700; background: transparent; }
QLabel#guideLead { font-size: 12pt; color: @muted; background: transparent; }
QLabel#guideHeading { font-size: 14pt; font-weight: 600; background: transparent; }
QLabel#guideStep { font-size: 11.5pt; font-weight: 600; background: transparent; }
QLabel#guideText { font-size: 10.5pt; background: transparent; }
QFrame#guideCode { background: @log_bg; border: 1px solid @border; border-radius: 9px; }
QLabel#guideCommand, QLineEdit[code="true"] { font-family: @fixed; font-size: 10pt; }
QLabel#guideCommand { background: transparent; }
QLineEdit#guideSearch { background: @input; border: 1px solid @border; border-radius: 16px; padding: 7px 10px 7px 7px; font-size: 10.5pt; }
QLineEdit#guideSearch:focus { border-color: @accent; }
QListWidget#guideContents { background: transparent; border: none; }
QListWidget#guideContents::item { border-radius: 7px; padding: 0 10px; color: @text; }
QListWidget#guideContents::item:disabled { color: @muted; padding: 0 10px 5px 10px; }
QListWidget#guideContents::item:hover:!disabled:!selected { background: @faint; }
QListWidget#guideContents::item:selected { background: @soft; color: @text; font-weight: 600; }
)");
    // Cards as dark as the page (High Contrast): the chosen tab is told by its outline.
    const bool flat = t.c(QStringLiteral("bg")) == t.c(QStringLiteral("card"));
    if (flat) {
        s += QStringLiteral("QTabBar#fileTabs::tab:selected { border: 1px solid @border; border-bottom: none; }\n");
        // ... and what can't be used now by a dashed line and grey letters (7 to 1): white ones a little less white looked alike.
        s += QStringLiteral("QPushButton:disabled, QToolButton#tool:disabled, QPushButton#primary:disabled, QPushButton#record:disabled, QToolButton#primary:disabled"
                            " { background: transparent; color: #949494; border: 1px dashed #949494; }\n"
                            "QToolButton#link:disabled, QToolButton#fileTool:disabled, QMenu::item:disabled, QCheckBox:disabled, QRadioButton:disabled,"
                            " QLineEdit:disabled, QSpinBox:disabled, QComboBox:disabled { color: #949494; }\n"
                            "QLineEdit:disabled, QSpinBox:disabled, QComboBox:disabled { border: 1px dashed #949494; }\n");
    }
    else if (t.c(QStringLiteral("log_bg")) == t.c(QStringLiteral("card")))
        s += QStringLiteral("QTabBar#fileTabs[over=\"terminal\"]::tab:selected { border: 1px solid @border; border-bottom: none; }\n");
    // The accent and the text, faint, over the background: a chosen button, a tab under the pointer.
    const auto over = [&t](const char* color, double part) {
        const QColor a(t.c(QString::fromLatin1(color))), b(t.c(QStringLiteral("bg")));
        const auto mix = [part](int x, int y) { return int(x * part + y * (1 - part) + 0.5); };
        return QColor(mix(a.red(), b.red()), mix(a.green(), b.green()), mix(a.blue(), b.blue())).name();
    };
    s.replace(QStringLiteral("@soft"), over("accent", 0.28));
    s.replace(QStringLiteral("@halfway"), over("accent", 0.55));
    s.replace(QStringLiteral("@faint_accent"), over("accent", 0.16));
    s.replace(QStringLiteral("@chosen"), fileviews::chosenColor(palette(t)).name());
    s.replace(QStringLiteral("@faint"), over("text", 0.07));
    {
        const QColor m(t.c("muted")), c(t.c("card"));
        s.replace(QStringLiteral("@unusable"), QColor((m.red() * 3 + c.red() * 2) / 5, (m.green() * 3 + c.green() * 2) / 5, (m.blue() * 3 + c.blue() * 2) / 5).name());
    }
    s.replace(QStringLiteral("@scroll"), over("text", flat ? 0.6 : 0.24));
    s.replace(QStringLiteral("@accent_hover"), accentHover(t));
    // Longest keys first, so "@accent" doesn't eat the start of "@accent_text".
    QStringList keys = t.colors.keys();
    std::sort(keys.begin(), keys.end(), [](const QString& a, const QString& b) { return a.size() > b.size(); });
    for (const QString& k : keys) s.replace(QLatin1Char('@') + k, t.colors.value(k));
    s.replace(QStringLiteral("@tick"), tick);
    s.replace(QStringLiteral("@dash"), isLight(t.c("accent_text")) ? QStringLiteral(":/dash.svg") : QStringLiteral(":/dash_dark.svg"));
    s.replace(QStringLiteral("@mark"), isLight(t.c("text")) ? QStringLiteral(":/check.svg") : QStringLiteral(":/check_dark.svg"));
#ifdef Q_OS_WIN
    s.replace(QStringLiteral("@letters"), QStringLiteral("Segoe UI"));
    s.replace(QStringLiteral("@fixed"), QStringLiteral("\"Cascadia Mono\", Consolas, monospace"));
#else
    s.replace(QStringLiteral("@letters"), QApplication::font().family());                 // the desktop's own
    s.replace(QStringLiteral("@fixed"), QLatin1Char('"') + fixedFamily() + QLatin1Char('"'));
#endif
    s.replace(QStringLiteral("@family"), QApplication::font().family());
    s.replace(QStringLiteral("@size"), QString::number(QApplication::font().pointSizeF()));
    const bool darkTheme = !isLight(t.c("bg"));
    s.replace(QStringLiteral("@open"), isLight(t.c("accent_text")) ? QStringLiteral(":/right_white.svg") : QStringLiteral(":/right_black.svg"));   // on the accent, as strong as the text there
    s.replace(QStringLiteral("@menuarrow"), isLight(t.c("accent_text")) ? QStringLiteral(":/down_white.svg") : QStringLiteral(":/down_black.svg"));
    s.replace(QStringLiteral("@down"), darkTheme ? QStringLiteral(":/down_light.svg") : QStringLiteral(":/down_dark.svg"));
    s.replace(QStringLiteral("@left"), darkTheme ? QStringLiteral(":/left_light.svg") : QStringLiteral(":/left_dark.svg"));
    s.replace(QStringLiteral("@right"), darkTheme ? QStringLiteral(":/right_light.svg") : QStringLiteral(":/right_dark.svg"));
    s.replace(QStringLiteral("@up"), darkTheme ? QStringLiteral(":/up_light.svg") : QStringLiteral(":/up_dark.svg"));
    return s;
}

static const Theme* s_now = nullptr;      // the whole app's theme
const Theme* now() { return s_now; }

void installStyle() { basestyle::install(); }

QPalette palette(const Theme& t)
{
    QPalette pal;
    const std::pair<QPalette::ColorRole, const char*> roles[] = {
        {QPalette::Window, "bg"},          {QPalette::Base, "input"},          {QPalette::AlternateBase, "log_bg"},
        {QPalette::Text, "text"},          {QPalette::WindowText, "text"},     {QPalette::Button, "card"},
        {QPalette::ButtonText, "text"},    {QPalette::Highlight, "accent"},    {QPalette::HighlightedText, "accent_text"},
        {QPalette::ToolTipBase, "card"},   {QPalette::ToolTipText, "text"},    {QPalette::PlaceholderText, "muted"},
        {QPalette::Mid, "border"},         {QPalette::Link, "accent"},         {QPalette::LinkVisited, "accent"},
    };
    for (const auto& [role, key] : roles) pal.setColor(role, QColor(t.c(QString::fromLatin1(key))));
    for (auto role : {QPalette::Text, QPalette::WindowText, QPalette::ButtonText})
        pal.setColor(QPalette::Disabled, role, QColor(t.c(QStringLiteral("muted"))));
    return pal;
}

QColor mark(const Theme& t, const QString& tone)
{
    const QColor c(t.c(tone));
    if (tone != QLatin1String("warn") || QColor(t.c(QStringLiteral("bg"))).lightnessF() < 0.5) return c;
    return QColor::fromHslF(0.108f, qBound(0.7f, float(c.hslSaturationF()), 0.95f), 0.45f);
}

void apply(const Theme& t)
{
    s_now = &t;
    QApplication::setPalette(palette(t));
    qApp->setStyleSheet(styleSheet(t));
}

static std::optional<QPalette> s_windowHad;   // before the preview

void preview(const Theme& t, const QList<QWidget*>& parts)
{
    // What paints itself asks for the theme, for the app's palette or for its window's.
    s_now = &t;
    const QPalette pal = palette(t);
    QApplication::setPalette(pal);
    QWidget* window = parts.first()->window();
    if (!s_windowHad) s_windowHad = window->palette();
    QPalette windows = pal;                // (as the style sheet's "QMainWindow { background }" makes it: these have the background)
    for (const auto role : {QPalette::Base, QPalette::Button}) windows.setColor(role, pal.color(QPalette::Window));
    window->setPalette(windows);
    const QString sheet = styleSheet(t);
    for (QWidget* w : parts) {
        w->setAutoFillBackground(true);    // (the window under them still has the old color)
        w->setPalette(pal);                // a style sheet's widgets take over nothing from the window by themselves
        w->setStyleSheet(sheet);
    }
}

void endPreview(const Theme& t, const QList<QWidget*>& parts)
{
    s_now = &t;
    QApplication::setPalette(palette(t));
    if (s_windowHad) parts.first()->window()->setPalette(*s_windowHad);
    s_windowHad.reset();
    for (QWidget* w : parts) {
        w->setAutoFillBackground(false);
        w->setPalette(QPalette());
        w->setStyleSheet(QString());
    }
}

}  // namespace themes
