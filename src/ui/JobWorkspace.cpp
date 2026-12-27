#include "cvatnative/ui/JobWorkspace.h"

#include "cvatnative/api/AnnotationsApi.h"
#include "cvatnative/api/JobsApi.h"
#include "cvatnative/api/LabelsApi.h"
#include "cvatnative/annotation/Geometry.h"
#include "cvatnative/annotation/AnnotationModel.h"
#include "cvatnative/core/Settings.h"
#include "cvatnative/inference/DetectorProcess.h"
#include "cvatnative/media/MediaService.h"
#include "cvatnative/storage/LocalStore.h"
#include "cvatnative/storage/RecoveryStore.h"
#include "cvatnative/ui/AnnotationCanvas.h"
#include "cvatnative/ui/DoorDetectorDialog.h"
#include "cvatnative/ui/Icons.h"
#include "cvatnative/ui/LabelPanel.h"

#include <QAction>
#include <QActionGroup>
#include <QClipboard>
#include <QBuffer>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QCheckBox>
#include <QColor>
#include <QComboBox>
#include <QCoreApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFutureWatcher>
#include <QGroupBox>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QIcon>
#include <QImage>
#include <QInputDialog>
#include <QKeyEvent>
#include <QKeySequenceEdit>
#include <QPixmap>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPalette>
#include <QPointer>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QSet>
#include <QShortcut>
#include <QSize>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStandardPaths>
#include <QSplitter>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QFormLayout>
#include <QFontMetrics>
#include <QFrame>
#include <QResizeEvent>
#include <QTextEdit>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWidgetAction>

#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <cmath>
#include <memory>
#include <utility>

namespace cvat {

class ToastWidget : public QFrame {
public:
    explicit ToastWidget(QWidget* parent = nullptr)
        : QFrame(parent)
    {
        setAttribute(Qt::WA_TransparentForMouseEvents, true);
        auto* layout = new QHBoxLayout(this);
        layout->setContentsMargins(18, 10, 18, 10);
        label_ = new QLabel(this);
        label_->setAlignment(Qt::AlignCenter);
        layout->addWidget(label_);

        hideTimer_ = new QTimer(this);
        hideTimer_->setSingleShot(true);
        connect(hideTimer_, &QTimer::timeout, this, [this]() {
            hide();
        });
        hide();
    }

    void showToast(const QString& text, bool isError = false, int durationMs = 3000)
    {
        label_->setText(text);
        if (isError) {
            setStyleSheet(QStringLiteral(
                "QFrame { background-color: rgba(30, 20, 24, 0.96); "
                "border: 1px solid #ef4444; border-radius: 8px; }"));
            label_->setStyleSheet(QStringLiteral("font-size: 13px; font-weight: 600; color: #fca5a5;"));
        } else {
            setStyleSheet(QStringLiteral(
                "QFrame { background-color: rgba(15, 28, 22, 0.96); "
                "border: 1px solid #22c55e; border-radius: 8px; }"));
            label_->setStyleSheet(QStringLiteral("font-size: 13px; font-weight: 600; color: #86efac;"));
        }
        adjustSize();
        if (parentWidget()) {
            const int x = (parentWidget()->width() - width()) / 2;
            const int y = 46;
            move(x, y);
        }
        show();
        raise();
        hideTimer_->start(durationMs);
    }

private:
    QLabel* label_ = nullptr;
    QTimer* hideTimer_ = nullptr;
};

class LabelRowWidget : public QWidget {
public:
    LabelRowWidget(int id, const QString& name, const QString& color, int count,
                   const QString& countSuffix, QWidget* parent = nullptr)
        : QWidget(parent), id_(id), name_(name), count_(count)
    {
        setAttribute(Qt::WA_Hover, true);
        auto* layout = new QHBoxLayout(this);
        layout->setContentsMargins(6, 4, 6, 4);
        layout->setSpacing(8);

        cb_ = new QCheckBox(this);
        cb_->setChecked(count > 0);

        auto* colorLabel = new QLabel(this);
        colorLabel->setAttribute(Qt::WA_TransparentForMouseEvents, true);
        QPixmap pixmap(12, 12);
        pixmap.fill(QColor(color.isEmpty() ? QStringLiteral("#888888") : color));
        colorLabel->setPixmap(pixmap);

        auto* nameLabel = new QLabel(name, this);
        nameLabel->setAttribute(Qt::WA_TransparentForMouseEvents, true);
        nameLabel->setStyleSheet(QStringLiteral("font-weight: 500;"));

        auto* countLabel = new QLabel(this);
        countLabel->setAttribute(Qt::WA_TransparentForMouseEvents, true);
        QString countStr = QStringLiteral("(%1)").arg(count);
        if (!countSuffix.isEmpty()) {
            countStr = QStringLiteral("(%1 %2)").arg(count).arg(countSuffix);
        }
        countLabel->setText(countStr);
        if (count > 0) {
            countLabel->setStyleSheet(QStringLiteral(
                "color: #0284c7; font-weight: 600; padding: 2px 7px; "
                "background: rgba(56, 189, 248, 0.15); border-radius: 4px; font-size: 11px;"));
        } else {
            countLabel->setStyleSheet(QStringLiteral("color: #94a3b8; font-size: 11px; padding: 2px 4px;"));
        }

        layout->addWidget(cb_);
        layout->addWidget(colorLabel);
        layout->addWidget(nameLabel);
        layout->addStretch(1);
        layout->addWidget(countLabel);

        setStyleSheet(QStringLiteral(
            "LabelRowWidget { border-radius: 4px; } "
            "LabelRowWidget:hover { background-color: rgba(255, 255, 255, 0.06); }"));
    }

    [[nodiscard]] int id() const { return id_; }
    [[nodiscard]] QString name() const { return name_; }
    [[nodiscard]] int count() const { return count_; }
    [[nodiscard]] bool isChecked() const { return cb_->isChecked(); }
    void setChecked(bool checked) { cb_->setChecked(checked); }

protected:
    void mousePressEvent(QMouseEvent* event) override
    {
        QWidget::mousePressEvent(event);
        cb_->toggle();
    }

private:
    int id_;
    QString name_;
    int count_;
    QCheckBox* cb_ = nullptr;
};

class LabelFilterWidget : public QWidget {
public:
    LabelFilterWidget(const QVector<Label>& labels,
                      const QHash<int, int>& counts,
                      const QString& countSuffix = QString(),
                      QWidget* parent = nullptr)
        : QWidget(parent)
    {
        auto* mainLayout = new QVBoxLayout(this);
        mainLayout->setContentsMargins(0, 0, 0, 0);
        mainLayout->setSpacing(6);

        auto* topLayout = new QHBoxLayout;
        topLayout->setContentsMargins(0, 0, 0, 0);
        topLayout->setSpacing(6);

        searchEdit_ = new QLineEdit(this);
        searchEdit_->setPlaceholderText(QStringLiteral("Search labels…"));
        searchEdit_->setClearButtonEnabled(true);
        topLayout->addWidget(searchEdit_, 1);

        selectAllBtn_ = new QPushButton(QStringLiteral("Select All"), this);
        selectNoneBtn_ = new QPushButton(QStringLiteral("Select None"), this);
        topLayout->addWidget(selectAllBtn_);
        topLayout->addWidget(selectNoneBtn_);
        mainLayout->addLayout(topLayout);

        scrollArea_ = new QScrollArea(this);
        scrollArea_->setWidgetResizable(true);
        scrollArea_->setFrameShape(QFrame::StyledPanel);
        scrollArea_->setMinimumHeight(180);
        scrollArea_->setMaximumHeight(260);

        container_ = new QWidget(scrollArea_);
        containerLayout_ = new QVBoxLayout(container_);
        containerLayout_->setContentsMargins(4, 4, 4, 4);
        containerLayout_->setSpacing(2);

        populateRows(labels, counts, countSuffix);

        scrollArea_->setWidget(container_);
        mainLayout->addWidget(scrollArea_, 1);

        connect(searchEdit_, &QLineEdit::textChanged, this, [this](const QString& query) {
            const QString trimmed = query.trimmed();
            for (auto* row : rows_) {
                const bool match = trimmed.isEmpty() ||
                                   row->name().contains(trimmed, Qt::CaseInsensitive);
                row->setVisible(match);
            }
        });

        connect(selectAllBtn_, &QPushButton::clicked, this, [this]() {
            for (auto* row : rows_) {
                if (row->isVisible()) {
                    row->setChecked(true);
                }
            }
        });

        connect(selectNoneBtn_, &QPushButton::clicked, this, [this]() {
            for (auto* row : rows_) {
                row->setChecked(false);
            }
        });
    }

    void reload(const QVector<Label>& labels,
                const QHash<int, int>& counts,
                const QString& countSuffix = QString())
    {
        populateRows(labels, counts, countSuffix);
        if (!searchEdit_->text().isEmpty()) {
            const QString trimmed = searchEdit_->text().trimmed();
            for (auto* row : rows_) {
                row->setVisible(trimmed.isEmpty() || row->name().contains(trimmed, Qt::CaseInsensitive));
            }
        }
    }

    [[nodiscard]] bool hasMatchingLabels() const { return !rows_.isEmpty(); }

    [[nodiscard]] QSet<int> selectedLabelIds() const
    {
        QSet<int> result;
        for (auto* row : rows_) {
            if (row->isChecked()) {
                result.insert(row->id());
            }
        }
        return result;
    }

private:
    void populateRows(const QVector<Label>& labels,
                      const QHash<int, int>& counts,
                      const QString& countSuffix)
    {
        for (auto* row : rows_) {
            containerLayout_->removeWidget(row);
            delete row;
        }
        rows_.clear();
        QLayoutItem* item;
        while ((item = containerLayout_->takeAt(0)) != nullptr) {
            if (item->widget()) {
                delete item->widget();
            }
            delete item;
        }

        for (const auto& label : labels) {
            const int count = counts.value(label.id, 0);
            if (count <= 0) {
                continue; // Only show labels present on current frame!
            }
            auto* row = new LabelRowWidget(label.id, label.name, label.color, count,
                                           countSuffix, container_);
            containerLayout_->addWidget(row);
            rows_.push_back(row);
        }

        if (rows_.isEmpty()) {
            auto* emptyLabel = new QLabel(QStringLiteral("No matching annotations on this frame"), container_);
            emptyLabel->setStyleSheet(QStringLiteral("color: #888; padding: 16px; font-style: italic;"));
            emptyLabel->setAlignment(Qt::AlignCenter);
            containerLayout_->addWidget(emptyLabel);
        } else {
            for (auto* row : rows_) {
                row->setChecked(true);
            }
        }

        containerLayout_->addStretch(1);
    }

    QLineEdit* searchEdit_ = nullptr;
    QPushButton* selectAllBtn_ = nullptr;
    QPushButton* selectNoneBtn_ = nullptr;
    QScrollArea* scrollArea_ = nullptr;
    QWidget* container_ = nullptr;
    QVBoxLayout* containerLayout_ = nullptr;
    QVector<LabelRowWidget*> rows_;
};

namespace {
class ArrowNavigationFilter : public QObject {
public:
    explicit ArrowNavigationFilter(QListWidget* list, QObject* parent = nullptr)
        : QObject(parent), list_(list) {}
protected:
    bool eventFilter(QObject* obj, QEvent* event) override {
        if (event->type() == QEvent::KeyPress) {
            auto* keyEvent = static_cast<QKeyEvent*>(event);
            if (keyEvent->key() == Qt::Key_Down) {
                int next = list_->currentRow() + 1;
                while (next < list_->count() && list_->item(next)->isHidden()) ++next;
                if (next < list_->count()) list_->setCurrentRow(next);
                return true;
            }
            if (keyEvent->key() == Qt::Key_Up) {
                int prev = list_->currentRow() - 1;
                while (prev >= 0 && list_->item(prev)->isHidden()) --prev;
                if (prev >= 0) list_->setCurrentRow(prev);
                return true;
            }
        }
        return QObject::eventFilter(obj, event);
    }
private:
    QListWidget* list_ = nullptr;
};

QString shapeTypeName(const QString& type)
{
    if (type == QStringLiteral("rectangle")) return QStringLiteral("rectangle");
    if (type == QStringLiteral("polygon")) return QStringLiteral("polygon");
    if (type == QStringLiteral("polyline")) return QStringLiteral("polyline");
    if (type == QStringLiteral("points")) return QStringLiteral("points");
    if (type == QStringLiteral("ellipse")) return QStringLiteral("ellipse");
    if (type == QStringLiteral("mask")) return QStringLiteral("mask");
    if (type == QStringLiteral("cuboid")) return QStringLiteral("cuboid");
    if (type == QStringLiteral("skeleton")) return QStringLiteral("skeleton");
    return type;
}

// One copyable label from a shape. Offsets are measured from the centre of the
// whole copied group, so several labels keep their layout when pasted together.
CopiedTemplate templateFromShape(const Shape& shape, const Label* label,
                                 const QRectF& box, const QPointF& anchor)
{
    CopiedTemplate tmpl;
    tmpl.valid = true;
    tmpl.labelId = shape.labelId;
    tmpl.labelName = label ? label->name : QStringLiteral("label %1").arg(shape.labelId);
    tmpl.color = label ? QColor(label->color) : QColor(76, 154, 255);
    tmpl.shapeType = shape.type;
    tmpl.attributes = shape.attributes;
    tmpl.occluded = shape.occluded;
    tmpl.rotation = shape.rotation;
    tmpl.zOrder = shape.zOrder;

    const QPointF centre = box.center();
    tmpl.offset = centre - anchor;
    const bool boxLike = tmpl.shapeType == QStringLiteral("rectangle") ||
                         tmpl.shapeType == QStringLiteral("ellipse") ||
                         tmpl.shapeType == QStringLiteral("mask");
    // The template keeps the unrotated size; rotation is stored separately.
    const RectD rect = Geometry::rectangle(shape.points);
    tmpl.width = std::max(2.0, boxLike ? rect.width : box.width());
    tmpl.height = std::max(2.0, boxLike ? rect.height : box.height());
    if (boxLike) {
        tmpl.relativePoints = {-tmpl.width / 2.0, -tmpl.height / 2.0,
                                tmpl.width / 2.0,  tmpl.height / 2.0};
    } else {
        for (int i = 0; i + 1 < shape.points.size(); i += 2) {
            tmpl.relativePoints.push_back(shape.points[i] - centre.x());
            tmpl.relativePoints.push_back(shape.points[i + 1] - centre.y());
        }
    }
    return tmpl;
}

// Single-key shortcuts are ignored while typing; automatic key dispatch uses
// the same rule so it never redirects focus from a text field.
bool isTextEditingFocused(QWidget* widget)
{
    QWidget* focused = widget ? widget->focusWidget() : nullptr;
    return focused && (qobject_cast<QLineEdit*>(focused) || qobject_cast<QTextEdit*>(focused));
}
} // namespace

JobWorkspace::JobWorkspace(const Job& job, AnnotationsApi* annotations, JobsApi* jobs,
                           LabelsApi* labels, MediaService* media,
                           RecoveryStore* recovery, LocalStore* store,
                           QWidget* parent)
    : QWidget(parent),
      job_(job),
      annotations_(annotations),
      jobs_(jobs),
      labelsApi_(labels),
      media_(media),
      recovery_(recovery),
      store_(store),
      model_(new AnnotationModel(this))
{
    frameDebounce_ = new QTimer(this);
    frameDebounce_->setSingleShot(true);
    frameDebounce_->setInterval(120);
    connect(frameDebounce_, &QTimer::timeout, this, [this]() {
        requestFrame(requestedFrame_);
    });

    autoDrawTimer_ = new QTimer(this);
    autoDrawTimer_->setSingleShot(true);
    connect(autoDrawTimer_, &QTimer::timeout, this, [this]() { dispatchAutoKey(Qt::Key_N); });
    autoPasteTimer_ = new QTimer(this);
    autoPasteTimer_->setSingleShot(true);
    connect(autoPasteTimer_, &QTimer::timeout, this, [this]() { dispatchAutoKey(Qt::Key_V); });

    snapshotTimer_ = new QTimer(this);
    snapshotTimer_->setSingleShot(true);
    snapshotTimer_->setInterval(2000);
    connect(snapshotTimer_, &QTimer::timeout, this, [this]() { saveLocalSnapshot(); });

    setupUi();
    connectModel();
    applyActionShortcuts();
    load();

    // New users get a one-time tour of the workspace. The Guide button and F1
    // reopen it at any time.
    if (!Settings::instance().guideSeen()) {
        QTimer::singleShot(900, this, [this]() {
            if (!Settings::instance().guideSeen()) {
                showGuideDialog();
            }
        });
    }

    autosaveTimer_ = new QTimer(this);
    autosaveTimer_->setInterval(std::max(5, Settings::instance().autosaveSeconds()) * 1000);
    connect(autosaveTimer_, &QTimer::timeout, this, [this]() {
        if (!model_->isDirty()) {
            return;
        }
        saveLocalSnapshot();
        if (Settings::instance().remoteAutosave()) {
            saveRemote({}, true);
        }
    });
    autosaveTimer_->start();
}

JobWorkspace::~JobWorkspace()
{
    if (doorDetector_) delete doorDetector_.data();
    if (model_ && model_->isDirty()) {
        saveLocalSnapshot();
    }
    if (frameRequest_) {
        frameRequest_->cancel();
        frameRequest_ = nullptr;
    }
}

void JobWorkspace::addFullscreenControl(QAction* action)
{
    auto* button = new QToolButton(toolbar_);
    button->setDefaultAction(action);
    button->setToolButtonStyle(Qt::ToolButtonTextOnly);
    toolbar_->addWidget(button);
}

void JobWorkspace::setupUi()
{
    toast_ = new ToastWidget(this);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    auto shouldIgnoreSingleKey = [this]() -> bool { return isTextEditingFocused(this); };

    toolbar_ = new QToolBar(this);
    toolbar_->setMovable(false);
    toolbar_->setIconSize(QSize(20, 20));
    toolbar_->setToolButtonStyle(Qt::ToolButtonIconOnly);
    toolbar_->setStyleSheet(QStringLiteral(
        "QToolBar { spacing: 4px; padding: 5px 8px; border-bottom: 1px solid palette(mid); }"
        "QToolButton { border: 1px solid transparent; padding: 3px; border-radius: 6px; }"
        "QToolButton:enabled:hover { background: palette(alternate-base); border-color: palette(mid); }"
        "QToolButton:enabled:pressed { background: palette(midlight); }"
        "QToolButton:checked { background-color: palette(highlight); "
        "color: palette(highlighted-text); }"
        "QToolButton:checked:hover { background-color: palette(highlight); border-color: palette(highlight); }"));
    layout->addWidget(toolbar_);

    // Keep the main workspace actions visible as text buttons.
    auto addPrimaryButton = [this](QAction* action) {
        auto* button = new QToolButton(toolbar_);
        button->setDefaultAction(action);
        button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        button->setFocusPolicy(Qt::NoFocus);
        toolbar_->addWidget(button);
    };

    // Left: navigation and the current job.
    auto* back = addIconAction(toolbar_, Icon::Back, QStringLiteral("Back"));
    back->setShortcut(QKeySequence(QStringLiteral("Alt+Left")));
    back->setShortcutContext(Qt::WindowShortcut);
    this->addAction(back);
    connect(back, &QAction::triggered, this, &JobWorkspace::requestBack);

    titleLabel_ = new QLabel(this);
    titleLabel_->setStyleSheet(QStringLiteral("font-weight: 600; padding: 0 12px;"));
    titleLabel_->setMaximumWidth(280);
    toolbar_->addWidget(titleLabel_);

    toolbar_->addSeparator();

    auto* refresh = makeAction(Icon::Update, QStringLiteral("Refresh"), this);
    refresh->setToolTip(QStringLiteral("Reload this job and its labels from the server"));
    addPrimaryButton(refresh);
    connect(refresh, &QAction::triggered, this, &JobWorkspace::refreshJob);

    // Centre: annotation actions.
    saveAction_ = makeAction(Icon::Save, QStringLiteral("Save"), this);
    saveAction_->setShortcutContext(Qt::WindowShortcut);
    this->addAction(saveAction_);
    addPrimaryButton(saveAction_);
    connect(saveAction_, &QAction::triggered, this, [this, shouldIgnoreSingleKey]() {
        if (shouldIgnoreSingleKey()) return;
        saveRemote();
    });

    toolGroup_ = new QActionGroup(this);
    toolGroup_->setExclusive(true);
    auto addTool = [this](Icon icon, const QString& text, CanvasTool tool) {
        auto* action = makeCheckableAction(icon, text, this);
        action->setData(static_cast<int>(tool));
        this->addAction(action);
        toolGroup_->addAction(action);
        connect(action, &QAction::toggled, action, [action]() { refreshIcon(action); });
        return action;
    };
    auto* selectTool = addTool(Icon::Pointer, QStringLiteral("Select"), CanvasTool::Select);
    selectTool->setShortcut(QKeySequence(QStringLiteral("Q")));
    selectTool->setShortcutContext(Qt::WindowShortcut);
    selectTool->setToolTip(QStringLiteral("Select and edit annotations (Q)"));
    selectTool->setChecked(true);
    toolbar_->addAction(selectTool);

    // A visible marquee tool makes area selection discoverable. The footer's
    // Multi-label checkbox stays in sync with this button.
    boxSelectAction_ = makeCheckableAction(Icon::SelectionBox, QStringLiteral("Selection box"), this);
    boxSelectAction_->setShortcut(QKeySequence(QStringLiteral("E")));
    boxSelectAction_->setShortcutContext(Qt::WindowShortcut);
    boxSelectAction_->setToolTip(QStringLiteral(
        "Drag a rectangle to select labels (E, Ctrl to add to the selection)"));
    this->addAction(boxSelectAction_);
    toolbar_->addAction(boxSelectAction_);
    connect(boxSelectAction_, &QAction::toggled, this, [this](bool on) {
        refreshIcon(boxSelectAction_);
        if (on) {
            activateTool(CanvasTool::Select);
        }
        canvas_->setAreaSelectionEnabled(on);
        Settings::instance().setMultiLabelCopy(on);
        Settings::instance().sync();
        if (multiLabelBox_ && multiLabelBox_->isChecked() != on) {
            const QSignalBlocker blocker(multiLabelBox_);
            multiLabelBox_->setChecked(on);
        }
    });

    // Rectangle needs a state action in the group, but the visible control is
    // the Draw button below; both N and R trigger that one button.
    addTool(Icon::Box, QStringLiteral("Rectangle"), CanvasTool::Rectangle);
    connect(toolGroup_, &QActionGroup::triggered, this, [this, shouldIgnoreSingleKey](QAction* action) {
        if (shouldIgnoreSingleKey()) return;
        if (canvas_->areaSelectionEnabled()) {
            canvas_->setAreaSelectionEnabled(false);
            if (boxSelectAction_) {
                const QSignalBlocker blocker(boxSelectAction_);
                boxSelectAction_->setChecked(false);
                refreshIcon(boxSelectAction_);
            }
            if (multiLabelBox_) {
                const QSignalBlocker blocker(multiLabelBox_);
                multiLabelBox_->setChecked(false);
            }
        }
        setTool(action->data().toInt());
    });

    auto* newLabelAction = makeAction(Icon::Box, QStringLiteral("Draw"), this);
    newLabelAction_ = newLabelAction;
    newLabelAction->setShortcuts({QKeySequence(QStringLiteral("N")), QKeySequence(QStringLiteral("R"))});
    newLabelAction->setShortcutContext(Qt::WindowShortcut);
    newLabelAction->setToolTip(QStringLiteral("Draw a rectangle with the active class (N or R)"));
    newLabelAction->setStatusTip(QStringLiteral("Start drawing a rectangle with the active class (N or R)"));
    this->addAction(newLabelAction);
    addPrimaryButton(newLabelAction);
    connect(newLabelAction, &QAction::triggered, this, [this, shouldIgnoreSingleKey]() {
        if (shouldIgnoreSingleKey()) return;
        const Label* activeLabel = model_->label(labelPanel_->activeLabel());
        if (!activeLabel) {
            setStatus(QStringLiteral("Choose a class first (L)"), true);
            return;
        }
        activateTool(CanvasTool::Rectangle);
        setStatus(QStringLiteral("Ready to draw '%1' (N/R)").arg(activeLabel->name));
    });

    autoAnnotateAction_ = new QAction(this);
    autoAnnotateAction_->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+Y")));
    autoAnnotateAction_->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    addAction(autoAnnotateAction_);
    connect(autoAnnotateAction_, &QAction::triggered, this, &JobWorkspace::chooseAutoAnnotationClass);

    auto* changeClassAction = makeAction(Icon::Tag, QStringLiteral("Change class"), this);
    changeClassAction->setShortcut(QKeySequence(QStringLiteral("L")));
    changeClassAction->setShortcutContext(Qt::WindowShortcut);
    changeClassAction->setToolTip(QStringLiteral("Choose the class to draw (L)"));
    changeClassAction->setStatusTip(QStringLiteral("Choose the active class for drawing (L)"));
    this->addAction(changeClassAction);
    toolbar_->addAction(changeClassAction);
    connect(changeClassAction, &QAction::triggered, this, [this, shouldIgnoreSingleKey]() {
        if (shouldIgnoreSingleKey()) return;
        showNewLabelDialog();
    });

    // [ and ] step the active class up and down the label list. They are not on
    // the toolbar; they exist for quick switching while drawing.
    for (const auto& binding : {std::pair<const char*, int>{"[", -1}, std::pair<const char*, int>{"]", 1}}) {
        auto* step = new QAction(binding.second < 0 ? QStringLiteral("Previous label")
                                                    : QStringLiteral("Next label"), this);
        step->setShortcut(QKeySequence(QString::fromLatin1(binding.first)));
        step->setShortcutContext(Qt::WindowShortcut);
        step->setToolTip(binding.second < 0 ? QStringLiteral("Previous label ([)")
                                            : QStringLiteral("Next label (])"));
        this->addAction(step);
        const int direction = binding.second;
        connect(step, &QAction::triggered, this, [this, shouldIgnoreSingleKey, direction]() {
            if (shouldIgnoreSingleKey()) return;
            stepActiveLabel(direction);
        });
    }

    // CVAT-style number hotkeys: Ctrl+N and Alt+N both relabel the selection
    // or pick the active class for new objects. Alt never creates a tag, so a
    // selected drawing is changed instead of adding an extra object. Tags stay
    // on Ctrl+Shift+number.
    auto addLabelHotkey = [this, shouldIgnoreSingleKey](
                              const QString& sequence, int digit, LabelShortcutMode mode) {
        auto* action = new QAction(this);
        action->setShortcut(QKeySequence(sequence));
        action->setShortcutContext(Qt::WindowShortcut);
        switch (mode) {
        case LabelShortcutMode::Tag:
            action->setToolTip(QStringLiteral("%1 — add a tag of the bound class").arg(sequence));
            break;
        case LabelShortcutMode::Alt:
            action->setToolTip(
                QStringLiteral("%1 — change the class of the selected label(s)").arg(sequence));
            break;
        case LabelShortcutMode::Ctrl:
            action->setToolTip(
                QStringLiteral("%1 — relabel selection / set the bound class").arg(sequence));
            break;
        }
        this->addAction(action);
        connect(action, &QAction::triggered, this,
                [this, shouldIgnoreSingleKey, digit, mode]() {
            if (shouldIgnoreSingleKey()) return;
            applyLabelShortcut(digit, mode);
        });
    };
    for (int digit = 1; digit <= 9; ++digit) {
        addLabelHotkey(QStringLiteral("Ctrl+%1").arg(digit), digit, LabelShortcutMode::Ctrl);
        addLabelHotkey(QStringLiteral("Alt+%1").arg(digit), digit, LabelShortcutMode::Alt);
        addLabelHotkey(QStringLiteral("Ctrl+Shift+%1").arg(digit), digit, LabelShortcutMode::Tag);
    }
    addLabelHotkey(QStringLiteral("Ctrl+0"), 0, LabelShortcutMode::Ctrl);
    addLabelHotkey(QStringLiteral("Alt+0"), 0, LabelShortcutMode::Alt);
    addLabelHotkey(QStringLiteral("Ctrl+Shift+0"), 0, LabelShortcutMode::Tag);

    auto* copyLabelAction = makeAction(Icon::Copy, QStringLiteral("Copy label"), this);
    copyLabelAction_ = copyLabelAction;
    copyLabelAction->setShortcutContext(Qt::WindowShortcut);
    copyLabelAction->setStatusTip(QStringLiteral("Copy the selected object's class and dimensions, or every selected label when Multi-label is on"));
    this->addAction(copyLabelAction);
    toolbar_->addAction(copyLabelAction);
    connect(copyLabelAction, &QAction::triggered, this, [this, shouldIgnoreSingleKey]() {
        if (shouldIgnoreSingleKey()) return;
        copyLabel();
    });

    auto* pasteLabelAction = makeAction(Icon::Paste, QStringLiteral("Place label"), this);
    pasteLabelAction_ = pasteLabelAction;
    pasteLabelAction->setShortcutContext(Qt::WindowShortcut);
    pasteLabelAction->setStatusTip(QStringLiteral("Place the copied class and dimensions onto the image"));
    this->addAction(pasteLabelAction);
    toolbar_->addAction(pasteLabelAction);
    connect(pasteLabelAction, &QAction::triggered, this, [this, shouldIgnoreSingleKey]() {
        if (shouldIgnoreSingleKey()) return;
        pasteLabel();
    });

    auto* bridgeButton = new QToolButton(this);
    setButtonIcon(bridgeButton, Icon::Layers);
    bridgeButton->setPopupMode(QToolButton::InstantPopup);
    bridgeButton->setToolButtonStyle(Qt::ToolButtonIconOnly);
    bridgeButton->setToolTip(QStringLiteral(
        "Bridge tools — copy/paste annotations, grow, move and relabel"));
    auto* bridgeMenu = new QMenu(bridgeButton);
    // Ctrl+C / Ctrl+V copy and paste the selected annotations on the current
    // frame, as in CVAT. The single-key C and V actions copy a label's class.
    auto* copyAnnotationsAction = addIconAction(bridgeMenu, Icon::Copy, QStringLiteral("Copy annotations"));
    connect(copyAnnotationsAction, &QAction::triggered, this, &JobWorkspace::copyAnnotations);
    copyAnnotationsAction->setShortcut(QKeySequence::Copy);
    copyAnnotationsAction->setShortcutContext(Qt::WindowShortcut);
    this->addAction(copyAnnotationsAction);

    auto* pasteAnnotationsAction = addIconAction(bridgeMenu, Icon::Paste, QStringLiteral("Paste annotations"));
    connect(pasteAnnotationsAction, &QAction::triggered, this, &JobWorkspace::pasteAnnotations);
    pasteAnnotationsAction->setShortcut(QKeySequence::Paste);
    pasteAnnotationsAction->setShortcutContext(Qt::WindowShortcut);
    this->addAction(pasteAnnotationsAction);
    bridgeMenu->addSeparator();
    connect(addIconAction(bridgeMenu, Icon::Trash, QStringLiteral("Delete annotations")), &QAction::triggered, this, &JobWorkspace::showDeleteDialog);
    auto* removeDuplicates = addIconAction(bridgeMenu, Icon::Trash, QStringLiteral("Delete duplicate annotations"));
    removeDuplicates->setStatusTip(QStringLiteral("Remove identical overlapping annotations on this frame"));
    connect(removeDuplicates, &QAction::triggered, this, [this]() {
        if (!annotationsLoaded_) {
            setStatus(QStringLiteral("Wait for annotations to load"), true);
            return;
        }
        const int removed = model_->removeDuplicateShapesOnCurrentFrame();
        const QString message = removed == 0
            ? QStringLiteral("No duplicate annotations on this frame")
            : tr("Removed %n duplicate annotation(s) on this frame", nullptr, removed);
        setStatus(message);
        showToast(message);
    });
    bridgeMenu->addAction(QStringLiteral("Grow / shrink rectangles"), this,
                          [this]() { showGrowDialog(false); });
    bridgeMenu->addAction(QStringLiteral("Grow / shrink selected labels"), this,
                          [this]() { showGrowDialog(true); });
    bridgeMenu->addAction(QStringLiteral("Move annotations"), this,
                          &JobWorkspace::showMoveDialog);
    relabelSelectionAction_ = addIconAction(
        bridgeMenu, Icon::Tag, QStringLiteral("Change class of selected labels"));
    relabelSelectionAction_->setShortcut(QKeySequence(QStringLiteral("Shift+L")));
    relabelSelectionAction_->setShortcutContext(Qt::WindowShortcut);
    relabelSelectionAction_->setToolTip(QStringLiteral(
        "Change only the class of selected labels (Shift+L); geometry, attributes and occlusion stay as they are"));
    relabelSelectionAction_->setStatusTip(QStringLiteral(
        "Select labels with Ctrl+click or Multi-label area selection, then change their class"));
    this->addAction(relabelSelectionAction_);
    connect(relabelSelectionAction_, &QAction::triggered, this, [this, shouldIgnoreSingleKey]() {
        if (shouldIgnoreSingleKey()) return;
        showRelabelDialog(true);
    });

    bridgeMenu->addAction(QStringLiteral("Relabel all classes on frame"), this,
                          [this]() { showRelabelDialog(); });
    bridgeButton->setMenu(bridgeMenu);
    toolbar_->addWidget(bridgeButton);

    // Undo and redo keep their curved arrows, but a text label next to each
    // one makes them clearly different from the page-navigation chevrons.
    toolbar_->addSeparator();
    undoAction_ = makeAction(Icon::Undo, QStringLiteral("Undo"), this);
    undoAction_->setShortcut(QKeySequence::Undo);
    undoAction_->setShortcutContext(Qt::WindowShortcut);
    undoAction_->setToolTip(QStringLiteral("Undo the last change (Ctrl+Z)"));
    this->addAction(undoAction_);
    addPrimaryButton(undoAction_);
    connect(undoAction_, &QAction::triggered, this, [this]() { model_->undo(); });

    redoAction_ = makeAction(Icon::Redo, QStringLiteral("Redo"), this);
    redoAction_->setShortcut(QKeySequence::Redo);
    redoAction_->setShortcutContext(Qt::WindowShortcut);
    redoAction_->setToolTip(QStringLiteral("Redo the last undone change (Ctrl+Shift+Z)"));
    this->addAction(redoAction_);
    addPrimaryButton(redoAction_);
    connect(redoAction_, &QAction::triggered, this, [this]() { model_->redo(); });

    deleteAction_ = makeAction(Icon::Trash, QStringLiteral("Delete"), this);
    deleteAction_->setShortcut(QKeySequence::Delete);
    deleteAction_->setShortcutContext(Qt::WindowShortcut);
    deleteAction_->setToolTip(QStringLiteral("Delete the selected labels (Del)"));
    this->addAction(deleteAction_);
    toolbar_->addAction(deleteAction_);
    connect(deleteAction_, &QAction::triggered, this, &JobWorkspace::deleteSelection);

    rotateAction_ = makeAction(Icon::Rotate, QStringLiteral("Rotate"), this);
    rotateAction_->setShortcut(QKeySequence(QStringLiteral("T")));
    rotateAction_->setShortcutContext(Qt::WindowShortcut);
    rotateAction_->setToolTip(QStringLiteral(
        "Rotate selected labels 15° clockwise (T); hold Shift for counter-clockwise"));
    rotateAction_->setStatusTip(QStringLiteral(
        "Rotate the selected labels 15° clockwise (Shift for counter-clockwise)"));
    this->addAction(rotateAction_);
    toolbar_->addAction(rotateAction_);
    connect(rotateAction_, &QAction::triggered, this, [this]() {
        const double direction =
            (QGuiApplication::queryKeyboardModifiers() & Qt::ShiftModifier) ? -15.0 : 15.0;
        rotateSelection(direction);
    });

    // Page navigation is its own group with double-chevron icons and a visible
    // page counter, so it can never be mistaken for undo/redo.
    toolbar_->addSeparator();
    previousFrameAction_ = makeAction(Icon::Previous, QStringLiteral("Previous"), this);
    previousFrameAction_->setShortcut(QKeySequence(QStringLiteral("D")));
    previousFrameAction_->setShortcutContext(Qt::WindowShortcut);
    previousFrameAction_->setToolTip(QStringLiteral("Go to the previous page / frame (D)"));
    this->addAction(previousFrameAction_);
    addPrimaryButton(previousFrameAction_);
    connect(previousFrameAction_, &QAction::triggered, this, [this, shouldIgnoreSingleKey]() {
        if (shouldIgnoreSingleKey()) return;
        setFrame(model_->currentFrame() - 1);
    });

    frameNavLabel_ = new QLabel(this);
    frameNavLabel_->setAlignment(Qt::AlignCenter);
    frameNavLabel_->setMinimumWidth(104);
    frameNavLabel_->setStyleSheet(QStringLiteral("font-weight: 600; padding: 0 6px;"));
    frameNavLabel_->setToolTip(QStringLiteral("Current page and the last page of this job"));
    toolbar_->addWidget(frameNavLabel_);
    updateFrameNav();

    nextFrameAction_ = makeAction(Icon::Next, QStringLiteral("Next"), this);
    nextFrameAction_->setShortcut(QKeySequence(QStringLiteral("F")));
    nextFrameAction_->setShortcutContext(Qt::WindowShortcut);
    nextFrameAction_->setToolTip(QStringLiteral("Go to the next page / frame (F)"));
    this->addAction(nextFrameAction_);
    addPrimaryButton(nextFrameAction_);
    connect(nextFrameAction_, &QAction::triggered, this, [this, shouldIgnoreSingleKey]() {
        if (shouldIgnoreSingleKey()) return;
        setFrame(model_->currentFrame() + 1);
    });

    auto* goToFrame = new QAction(QStringLiteral("Go to frame…"), this);
    goToFrame->setShortcut(QKeySequence(QStringLiteral("Ctrl+G")));
    goToFrame->setShortcutContext(Qt::WindowShortcut);
    goToFrame->setToolTip(QStringLiteral("Jump to a frame number (Ctrl+G)"));
    this->addAction(goToFrame);
    connect(goToFrame, &QAction::triggered, this, &JobWorkspace::showGoToFrameDialog);

    auto* zoomIn = addIconAction(toolbar_, Icon::ZoomIn, QStringLiteral("Zoom in"));
    connect(zoomIn, &QAction::triggered, this, [this]() { canvas_->zoomIn(); });
    auto* zoomOut = addIconAction(toolbar_, Icon::ZoomOut, QStringLiteral("Zoom out"));
    connect(zoomOut, &QAction::triggered, this, [this]() { canvas_->zoomOut(); });
    auto* fit = addIconAction(toolbar_, Icon::FitView, QStringLiteral("Fit"));
    auto* guides = makeCheckableAction(Icon::Crosshair, QStringLiteral("Guides"), this);
    this->addAction(guides);
    toolbar_->addAction(guides);
    guides->setChecked(true);
    refreshIcon(guides);
    guides->setToolTip(QStringLiteral("Show crosshair guides that follow the pointer"));
    connect(guides, &QAction::toggled, guides, [guides]() { refreshIcon(guides); });
    connect(guides, &QAction::toggled, this, [this](bool on) { canvas_->setCrosshairEnabled(on); });
    connect(fit, &QAction::triggered, this, [this]() { canvas_->fitToView(); });

    toolbar_->addSeparator();
    auto* guideAction = makeAction(Icon::Help, QStringLiteral("Guide"), this);
    guideAction->setShortcut(QKeySequence::HelpContents);
    guideAction->setShortcutContext(Qt::WindowShortcut);
    guideAction->setToolTip(QStringLiteral("Open the quick guide (F1)"));
    this->addAction(guideAction);
    addPrimaryButton(guideAction);
    connect(guideAction, &QAction::triggered, this, &JobWorkspace::showGuide);

    // Right-side panel toggle sits at the end of the view-control group.
    sidebarToggle_ = new QToolButton(toolbar_);
    setCheckableButtonIcon(sidebarToggle_, Icon::Sidebar);
    sidebarToggle_->setCheckable(true);
    sidebarToggle_->setChecked(true);
    refreshIcon(sidebarToggle_);
    sidebarToggle_->setFocusPolicy(Qt::NoFocus);
    sidebarToggle_->setToolTip(QStringLiteral("Show or hide the sidebar"));
    toolbar_->addSeparator();
    toolbar_->addWidget(sidebarToggle_);

    splitter_ = new QSplitter(Qt::Horizontal, this);
    canvas_ = new AnnotationCanvas(splitter_);
    canvas_->setGuideColor(QColor(Settings::instance().guideColor()));
    canvas_->setModel(model_);
    splitter_->addWidget(canvas_);

    auto* side = new QWidget(splitter_);
    sidePanel_ = side;
    auto* sideLayout = new QVBoxLayout(side);
    sideLayout->setContentsMargins(10, 10, 10, 10);
    sideLayout->setSpacing(10);
    side->setStyleSheet(QStringLiteral(
        "QGroupBox { border: 1px solid palette(mid); border-radius: 6px; margin-top: 0.65em;"
        " padding-top: 0.35em; font-weight: 600; }"
        "QGroupBox::title { subcontrol-origin: margin; subcontrol-position: top left;"
        " left: 8px; padding: 0 4px; }"));
    labelPanel_ = new LabelPanel(side);
    sideLayout->addWidget(labelPanel_, 1);

    // Auto actions live directly under the Labels card so the toggles are
    // visible without opening a menu; the same values are also in Settings.
    auto* autoGroup = new QGroupBox(QStringLiteral("Auto actions"), side);
    autoGroup->setToolTip(QStringLiteral(
        "After each new shape, optionally send N to draw again or repeat label placement"));
    auto* autoForm = new QFormLayout(autoGroup);
    autoForm->setContentsMargins(8, 6, 8, 6);

    auto makeDelaySpin = [autoGroup]() {
        auto* spin = new QSpinBox(autoGroup);
        spin->setRange(0, 10000);
        spin->setSingleStep(50);
        spin->setSuffix(QStringLiteral(" ms"));
        spin->setToolTip(QStringLiteral("Delay after a shape is created"));
        return spin;
    };
    autoDrawBox_ = new QCheckBox(QStringLiteral("Auto draw (N)"), autoGroup);
    autoDrawDelaySpin_ = makeDelaySpin();
    autoForm->addRow(autoDrawBox_, autoDrawDelaySpin_);
    autoPasteBox_ = new QCheckBox(QStringLiteral("Auto paste"), autoGroup);
    autoPasteDelaySpin_ = makeDelaySpin();
    autoForm->addRow(autoPasteBox_, autoPasteDelaySpin_);

    auto& settings = Settings::instance();
    autoDrawBox_->setChecked(settings.autoDrawAfterCreate());
    autoDrawDelaySpin_->setValue(settings.autoDrawDelayMs());
    autoPasteBox_->setChecked(settings.autoPasteAfterCreate());
    autoPasteDelaySpin_->setValue(settings.autoPasteDelayMs());
    autoDrawDelaySpin_->setEnabled(autoDrawBox_->isChecked());
    autoPasteDelaySpin_->setEnabled(autoPasteBox_->isChecked());

    auto persistAuto = [this]() {
        auto& store = Settings::instance();
        store.setAutoDrawAfterCreate(autoDrawBox_->isChecked());
        store.setAutoDrawDelayMs(autoDrawDelaySpin_->value());
        store.setAutoPasteAfterCreate(autoPasteBox_->isChecked());
        store.setAutoPasteDelayMs(autoPasteDelaySpin_->value());
        store.sync();
    };
    connect(autoDrawBox_, &QCheckBox::toggled, this, [this, persistAuto](bool on) {
        autoDrawDelaySpin_->setEnabled(on);
        persistAuto();
    });
    connect(autoPasteBox_, &QCheckBox::toggled, this, [this, persistAuto](bool on) {
        autoPasteDelaySpin_->setEnabled(on);
        persistAuto();
    });
    connect(autoDrawDelaySpin_, &QSpinBox::valueChanged, this,
            [persistAuto](int) { persistAuto(); });
    connect(autoPasteDelaySpin_, &QSpinBox::valueChanged, this,
            [persistAuto](int) { persistAuto(); });
    sideLayout->addWidget(autoGroup);

    auto* objectGroup = new QGroupBox(QStringLiteral("Objects on this frame"), side);
    auto* objectLayout = new QVBoxLayout(objectGroup);
    objectList_ = new QListWidget(objectGroup);
    objectList_->setAlternatingRowColors(true);
    canvas_->installEventFilter(this);
    canvas_->viewport()->installEventFilter(this);
    objectLayout->addWidget(objectList_);
    objectCountLabel_ = new QLabel(QStringLiteral("0 objects on this frame"), objectGroup);
    objectCountLabel_->setStyleSheet(QStringLiteral("color: palette(window-text); padding: 0 2px;"));
    objectCountLabel_->setToolTip(
        QStringLiteral("Objects and tags with a position on the current frame"));
    objectLayout->addWidget(objectCountLabel_);
    sideLayout->addWidget(objectGroup);
    splitter_->addWidget(side);
    splitter_->setCollapsible(1, true);
    splitter_->setStretchFactor(0, 1);
    splitter_->setStretchFactor(1, 0);
    splitter_->setSizes({1000, 420});
    sidebarSizes_ = splitter_->sizes();
    layout->addWidget(splitter_, 1);

    connect(sidebarToggle_, &QToolButton::toggled, this, [this](bool show) {
        refreshIcon(sidebarToggle_);
        if (!sidePanel_ || !splitter_) {
            return;
        }
        if (show) {
            sidePanel_->show();
            if (!sidebarSizes_.isEmpty()) {
                splitter_->setSizes(sidebarSizes_);
            }
        } else {
            sidebarSizes_ = splitter_->sizes();
            sidePanel_->hide();
        }
    });

    auto* footer = new QHBoxLayout;
    footer->setContentsMargins(10, 5, 10, 6);
    statusLabel_ = new QLabel(this);
    statusLabel_->setStyleSheet(QStringLiteral("color: #888;"));
    dirtyLabel_ = new QLabel(this);
    dirtyLabel_->setStyleSheet(QStringLiteral("color: #d59b00; font-weight: 600;"));
    // Page navigator: type a page (frame) number and press Enter to jump there.
    footer->addWidget(new QLabel(QStringLiteral("Page"), this));
    pageSpin_ = new QSpinBox(this);
    pageSpin_->setRange(0, 0);
    pageSpin_->setMinimumWidth(90);
    pageSpin_->setKeyboardTracking(false);
    pageSpin_->setToolTip(QStringLiteral("Enter a page number and press Enter to go there"));
    footer->addWidget(pageSpin_);
    pageTotalLabel_ = new QLabel(this);
    footer->addWidget(pageTotalLabel_);
    connect(pageSpin_, &QSpinBox::valueChanged, this, [this](int value) {
        if (value != model_->currentFrame()) {
            setFrame(value);
        }
    });
    footer->addSpacing(12);
    auto* miniMapToggle = new QCheckBox(QStringLiteral("Minimap"), this);
    miniMapToggle->setToolTip(QStringLiteral("Show an overview of the frame when it is zoomed in"));
    miniMapToggle->setChecked(Settings::instance().showMiniMap());
    canvas_->setMiniMapEnabled(miniMapToggle->isChecked());
    connect(miniMapToggle, &QCheckBox::toggled, this, [this](bool on) {
        canvas_->setMiniMapEnabled(on);
        Settings::instance().setShowMiniMap(on);
        Settings::instance().sync();
    });
    footer->addWidget(miniMapToggle);
    footer->addSpacing(12);

    multiLabelBox_ = new QCheckBox(QStringLiteral("Multi-label"), this);
    multiLabelBox_->setToolTip(QStringLiteral(
        "Same control as the toolbar's Selection box: drag a rectangle to select labels"));
    const bool areaSelectionOn = Settings::instance().multiLabelCopy();
    multiLabelBox_->setChecked(areaSelectionOn);
    canvas_->setAreaSelectionEnabled(areaSelectionOn);
    if (boxSelectAction_) {
        const QSignalBlocker blocker(boxSelectAction_);
        boxSelectAction_->setChecked(areaSelectionOn);
        refreshIcon(boxSelectAction_);
    }
    connect(multiLabelBox_, &QCheckBox::toggled, this, [this](bool on) {
        canvas_->setAreaSelectionEnabled(on);
        Settings::instance().setMultiLabelCopy(on);
        Settings::instance().sync();
        if (boxSelectAction_ && boxSelectAction_->isChecked() != on) {
            const QSignalBlocker blocker(boxSelectAction_);
            boxSelectAction_->setChecked(on);
            refreshIcon(boxSelectAction_);
        }
        setStatus(on
            ? QStringLiteral("Multi-label on — drag a rectangle to select labels, then use Copy label and Place label or Shift+L to change their class")
            : QStringLiteral("Multi-label off — Copy label copies one label"));
    });
    footer->addWidget(multiLabelBox_);
    footer->addSpacing(12);

    auto* bindKeys = new QPushButton(makeIcon(Icon::Settings),
                                     QStringLiteral("Bind keys…"), this);
    bindKeys->setFocusPolicy(Qt::NoFocus);
    bindKeys->setToolTip(QStringLiteral(
        "Bind classes for Ctrl/Alt+number and tags for Ctrl+Shift+number"));
    connect(bindKeys, &QPushButton::clicked, this, &JobWorkspace::showHotkeyDialog);
    footer->addWidget(bindKeys);
    auto* shortcuts = new QPushButton(QStringLiteral("Action shortcuts…"), this);
    shortcuts->setFocusPolicy(Qt::NoFocus);
    connect(shortcuts, &QPushButton::clicked, this, &JobWorkspace::showActionShortcuts);
    footer->addWidget(shortcuts);
    footer->addSpacing(12);
    footer->addWidget(statusLabel_, 1);
    footer->addWidget(dirtyLabel_);
    layout->addLayout(footer);

    connect(canvas_, &AnnotationCanvas::statusMessage, this, [this](const QString& message) {
        setStatus(message);
    });
    connect(canvas_, &AnnotationCanvas::detectionRegionDrawn, this, [this](const QImage& crop, const QRect& region) {
        if (selectingDoorRegion_) {
            selectingDoorRegion_ = false;
            activateTool(CanvasTool::Select);
            if (doorDetector_) doorDetector_->setRegion(region);
        } else {
            detectRegion(crop, region);
        }
    });
    connect(canvas_, &AnnotationCanvas::shapeCreated, this, [this](const QString&) {
        scheduleAutoKey(true);
        scheduleAutoKey(false);
    });
    connect(canvas_, &AnnotationCanvas::zoomChanged, this, [this](double zoom) {
        setStatus(QStringLiteral("Zoom %1%").arg(static_cast<int>(zoom * 100)));
    });
    connect(canvas_, &AnnotationCanvas::annotationContextMenuRequested,
            this, &JobWorkspace::showLabelContextMenu);
    connect(canvas_, &AnnotationCanvas::toolChanged, this, [this](CanvasTool tool) {
        if (tool != CanvasTool::AutoAnnotate) {
            resumeDetection_ = false;
            // A completed region emits toolChanged before detectionRegionDrawn.
            // Defer cancellation so the region signal can consume the selection.
            if (selectingDoorRegion_) {
                QTimer::singleShot(0, this, [this]() { selectingDoorRegion_ = false; });
            }
        }
        if (!toolGroup_) {
            return;
        }
        for (QAction* action : toolGroup_->actions()) {
            if (action->data().toInt() == static_cast<int>(tool)) {
                const QSignalBlocker blocker(action);
                action->setChecked(true);
                refreshIcon(action);
                break;
            }
        }
    });
    connect(labelPanel_, &LabelPanel::labelActivated, this,
            [this](int labelId) { canvas_->setActiveLabel(labelId); });
    connect(labelPanel_, &LabelPanel::attributesChanged, this,
            &JobWorkspace::changeAttributes);
    connect(labelPanel_, &LabelPanel::occludedChanged, this,
            &JobWorkspace::changeOccluded);
    connect(labelPanel_, &LabelPanel::deleteRequested, this,
            &JobWorkspace::deleteSelection);
    connect(labelPanel_, &LabelPanel::hideLabelsRequested, this, [this](const QSet<int>& ids) {
        if (!model_ || ids.isEmpty()) {
            return;
        }
        model_->setLabelsHidden(ids, true);
        setStatus(QStringLiteral("Hidden %1 class(es) — use Show or Show all in the sidebar")
                      .arg(ids.size()));
        ensureVisibleActiveLabel();
    });
    connect(labelPanel_, &LabelPanel::showLabelsRequested, this, [this](const QSet<int>& ids) {
        if (!model_ || ids.isEmpty()) {
            return;
        }
        model_->setLabelsHidden(ids, false);
        setStatus(QStringLiteral("Showing %1 class(es)").arg(ids.size()));
    });
    connect(labelPanel_, &LabelPanel::showAllLabelsRequested, this, [this]() {
        if (!model_) {
            return;
        }
        model_->showAllLabels();
        setStatus(QStringLiteral("All classes are visible"));
    });
    // Arrow-key navigation in the object list changes the current item, so it
    // goes through the same focus path as a double-click. refreshObjects() and
    // updateSelectionUi() block these signals, so programmatic selection never
    // moves the camera.
    auto focusObjectItem = [this](QListWidgetItem* item) {
        if (!item || !model_) {
            return;
        }
        const QString key = item->data(Qt::UserRole).toString();
        model_->selectOnly(key);
        if (canvas_->focusOnShape(key)) {
            setStatus(QStringLiteral("Zoomed to %1").arg(item->text()));
        } else {
            setStatus(QStringLiteral("This annotation has no position on the frame"));
        }
    };
    connect(objectList_, &QListWidget::currentItemChanged, this,
            [this, focusObjectItem](QListWidgetItem* current, QListWidgetItem*) {
        if (!current) {
            model_->clearSelection();
            return;
        }
        focusObjectItem(current);
    });
    connect(objectList_, &QListWidget::itemClicked, this, [this](QListWidgetItem* item) {
        if (model_) {
            model_->selectOnly(item->data(Qt::UserRole).toString());
        }
    });
    connect(objectList_, &QListWidget::itemDoubleClicked, this,
            [focusObjectItem](QListWidgetItem* item) { focusObjectItem(item); });
    // Double-clicking a label on the canvas zooms to it exactly like
    // double-clicking the matching row in the object list.
    connect(canvas_, &AnnotationCanvas::annotationActivated, this,
            [this, focusObjectItem](const QString& key) {
        for (int row = 0; row < objectList_->count(); ++row) {
            auto* item = objectList_->item(row);
            if (item->data(Qt::UserRole).toString() == key) {
                focusObjectItem(item);
                return;
            }
        }
        if (model_) {
            model_->selectOnly(key);
        }
        if (canvas_->focusOnShape(key)) {
            setStatus(QStringLiteral("Zoomed to the selected object"));
        }
    });
    connect(labelPanel_, &LabelPanel::labelDoubleClicked, this, [this](int labelId) {
        if (!model_) {
            return;
        }
        for (const auto& visible : model_->visibleShapes()) {
            if (visible.shape.labelId != labelId) {
                continue;
            }
            model_->selectOnly(visible.key);
            if (canvas_->focusOnShape(visible.key)) {
                const Label* label = model_->label(labelId);
                const QString name = label ? label->name
                                           : QStringLiteral("label %1").arg(labelId);
                setStatus(QStringLiteral("Zoomed to first '%1' on this frame").arg(name));
            }
            return;
        }
        const Label* label = model_->label(labelId);
        setStatus(QStringLiteral("No '%1' objects on this frame")
                      .arg(label ? label->name : QStringLiteral("label %1").arg(labelId)));
    });

    updateTitle();
    updateActions();
}

void JobWorkspace::connectModel()
{
    connect(model_, &AnnotationModel::changed, this, [this]() {
        refreshObjects();
        updateActions();
        updateTitle();
        if (snapshotTimer_) {
            snapshotTimer_->start();
        }
    });
    connect(model_, &AnnotationModel::selectionChanged, this, [this]() {
        updateSelectionUi();
        updateActions();
    });
    connect(model_, &AnnotationModel::visibilityChanged, this, [this]() {
        canvas_->refreshItems();
        refreshObjects();
        labelPanel_->setHiddenLabels(model_->hiddenLabels());
    });
    connect(model_, &AnnotationModel::dirtyChanged, this, [this](bool) {
        updateTitle();
        updateActions();
    });
    connect(model_, &AnnotationModel::undoStackChanged, this, [this]() { updateActions(); });
    connect(model_, &AnnotationModel::frameChanged, this, [this](int frame) {
        QSignalBlocker pageBlocker(pageSpin_);
        pageSpin_->setValue(frame);
        updateFrameNav();
    });
}

void JobWorkspace::load()
{
    setStatus(QStringLiteral("Loading job…"));
    loadLabels();
    loadMeta();
    loadAnnotations();
    setFrame(firstFrame());
}

void JobWorkspace::refreshJob()
{
    loadLabels();
    loadMeta();
    const int frame = model_->currentFrame();
    const FrameCache::Key key{job_.id, frame, QStringLiteral("compressed")};
    media_->cache()->remove(key);
    media_->cache()->removeDisk(key);
    displayedFrame_ = -1;
    cancelDetection();
    setFrame(frame);
    if (!isDirty() && !saving_ && !loadingAnnotations_) {
        loadAnnotations();
    } else if (isDirty() || saving_) {
        showToast(QStringLiteral("Refreshing labels and frame. Local edits are kept."));
    }
}

void JobWorkspace::loadLabels()
{
    const int projectId = job_.projectId;
    const int taskId = job_.taskId;
    const QPointer<JobWorkspace> self(this);
    const quint64 generation = ++labelGeneration_;
    auto apply = [this, self, generation](const QVector<Label>& labels) {
        if (!self || generation != labelGeneration_) {
            return;
        }
        labels_ = flattenLabelHierarchy(labels);
        model_->setLabels(labels_);
        labelPanel_->setLabels(labels_);
        labelPanel_->setHiddenLabels(model_->hiddenLabels());
        if (!labels_.isEmpty()) {
            int active = labelPanel_->activeLabel();
            if (std::none_of(labels_.cbegin(), labels_.cend(),
                             [active](const Label& label) { return label.id == active; })) {
                active = labels_.first().id;
            }
            labelPanel_->setActiveLabel(active);
            canvas_->setActiveLabel(active);
        } else {
            labelPanel_->setActiveLabel(0);
            canvas_->setActiveLabel(0);
            setStatus(QStringLiteral("This job has no labels"), true);
        }
    };

    labelsApi_->list(projectId, projectId > 0 ? 0 : taskId, {}, [this, self, apply, projectId, generation](
                                                              Result<QVector<Label>> result) {
        if (!self || generation != labelGeneration_) {
            return;
        }
        if (!result) {
            showToast(QStringLiteral("Could not load labels: ") + result.error().toString(), true);
            setStatus(QStringLiteral("Could not load labels: ") + result.error().toString(), true);
            return;
        }
        if (result->isEmpty() && projectId > 0) {
            labelsApi_->list(0, job_.taskId, {}, [this, self, apply, generation](Result<QVector<Label>> fallback) {
                if (!self || generation != labelGeneration_) {
                    return;
                }
                if (fallback) {
                    apply(*fallback);
                } else {
                    showToast(QStringLiteral("Could not load labels: ") +
                              fallback.error().toString(), true);
                }
            });
            return;
        }
        apply(*result);
    });
}

void JobWorkspace::loadMeta()
{
    const QPointer<JobWorkspace> self(this);
    media_->requestMeta(job_.id, [this, self](Result<DataMeta> result) {
        if (!self || !result) {
            return;
        }
        const DataMeta meta = *result;
        if (job_.frameCount <= 0 && meta.size > 0) {
            job_.frameCount = meta.size;
        }
        const int start = firstFrame();
        const int stop = lastFrame();
        if (stop >= start) {
            QSignalBlocker pageBlocker(pageSpin_);
            pageSpin_->setRange(start, stop);
            pageTotalLabel_->setText(QStringLiteral("of %1").arg(stop));
            updateFrameNav();
        }
    });
}

void JobWorkspace::loadAnnotations()
{
    const QPointer<JobWorkspace> self(this);
    const quint64 revision = model_->revision();
    loadingAnnotations_ = true;
    annotations_->get(job_.id, [this, self, revision](Result<LabeledData> result) {
        if (!self) {
            return;
        }
        loadingAnnotations_ = false;
        if (annotationsLoaded_ && (model_->revision() != revision || isDirty() || saving_)) {
            return;
        }
        if (!result) {
            setStatus(QStringLiteral("Could not load annotations: ") +
                      result.error().toString(), true);
            return;
        }
        model_->load(*result, model_->currentFrame());
        annotationsLoaded_ = true;
        if (!recoveryChecked_) {
            recoveryChecked_ = true;
            const auto snapshot = recovery_->loadSnapshot(job_.id, -1);
            if (snapshot && snapshot->toJson() != result->toJson()) {
                const auto saved = recovery_->snapshotTime(job_.id, -1);
                const QString when = saved.isValid()
                    ? saved.toLocalTime().toString(QStringLiteral("yyyy-MM-dd HH:mm"))
                    : QStringLiteral("earlier");
                const auto answer = QMessageBox::question(
                    this, QStringLiteral("Recover local draft"),
                    QStringLiteral("A local draft from %1 differs from the server. "
                                   "Load the local draft?").arg(when),
                    QMessageBox::Yes | QMessageBox::No);
                if (answer == QMessageBox::Yes) {
                    model_->load(*snapshot, model_->currentFrame());
                    setStatus(QStringLiteral("Recovered local draft"));
                } else if (store_) {
                    store_->removeSnapshot(job_.id, -1);
                }
            }
        }
        setFrame(model_->currentFrame());
        refreshObjects();
        updateActions();
        updateTitle();
        setStatus(QStringLiteral("Ready"));
    });
}

int JobWorkspace::firstFrame() const
{
    return std::max(0, job_.startFrame);
}

int JobWorkspace::lastFrame() const
{
    if (job_.stopFrame >= job_.startFrame) {
        return job_.stopFrame;
    }
    if (job_.frameCount > 0) {
        return firstFrame() + job_.frameCount - 1;
    }
    return firstFrame();
}

void JobWorkspace::showGoToFrameDialog()
{
    const int first = firstFrame();
    const int last = lastFrame();
    bool ok = false;
    const int frame = QInputDialog::getInt(
        this, QStringLiteral("Go to frame"),
        QStringLiteral("Frame (%1 to %2):").arg(first).arg(last),
        model_->currentFrame(), first, last, 1, &ok);
    if (ok) {
        setFrame(frame);
    }
}

void JobWorkspace::setFrame(int frame)
{
    const int clamped = std::max(firstFrame(), std::min(lastFrame(), frame));
    if (requestedFrame_ != clamped) {
        cancelDetection();
    }
    requestedFrame_ = clamped;
    model_->setCurrentFrame(clamped);
    {
        QSignalBlocker pageBlocker(pageSpin_);
        pageSpin_->setValue(clamped);
        updateFrameNav();
    }
    frameDebounce_->start();
    refreshObjects();
    updateTitle();
}

void JobWorkspace::updateFrameNav()
{
    if (!frameNavLabel_ || !model_) {
        return;
    }
    const int current = model_->currentFrame();
    const int last = lastFrame();
    frameNavLabel_->setText(QStringLiteral("Page %1 / %2").arg(current).arg(last));
    frameNavLabel_->setToolTip(QStringLiteral(
        "Page %1 of %2 — use Previous/Next, D/F, or Ctrl+G").arg(current).arg(last));
}

void JobWorkspace::requestFrame(int frame)
{
    const QPointer<JobWorkspace> self(this);
    const quint64 generation = ++frameGeneration_;
    setStatus(QStringLiteral("Loading frame %1…").arg(frame));
    frameRequest_ = media_->requestFrame(
        job_.id, frame, QStringLiteral("compressed"),
        [this, self, frame, generation](Result<QImage> result) {
            if (!self || generation != frameGeneration_) {
                return;
            }
            frameRequest_ = nullptr;
            if (frame != requestedFrame_) {
                return;
            }
            if (!result) {
                setStatus(QStringLiteral("Frame %1 failed: %2")
                              .arg(frame)
                              .arg(result.error().toString()),
                          true);
                return;
            }
            displayedFrame_ = frame;
            canvas_->setFrameImage(*result);
            setStatus(QStringLiteral("Frame %1 of %2")
                          .arg(frame - firstFrame() + 1)
                          .arg(lastFrame() - firstFrame() + 1));
            if (frame + 1 <= lastFrame()) {
                media_->requestFrame(job_.id, frame + 1, QStringLiteral("compressed"),
                                     [](Result<QImage>) {});
            }
        });
}

void JobWorkspace::refreshObjects()
{
    int shapeCount = 0;
    int tagCount = 0;
    {
        QSignalBlocker blocker(objectList_);
        objectList_->clear();
        if (model_) {
            for (const auto& visible : model_->visibleShapes()) {
                const Label* label = model_->label(visible.shape.labelId);
                const QString name = label ? label->name : QStringLiteral("label %1")
                                                      .arg(visible.shape.labelId);
                const QString kind = visible.fromTrack ? QStringLiteral("track")
                                                       : QStringLiteral("shape");
                auto* item = new QListWidgetItem(
                    QStringLiteral("%1  ·  %2").arg(name, shapeTypeName(visible.shape.type)),
                    objectList_);
                item->setToolTip(QStringLiteral("%1 · %2 · %3 #%4\nDouble-click or use arrow keys to zoom to this object")
                    .arg(name, shapeTypeName(visible.shape.type), kind)
                    .arg(visible.objectId));
                item->setData(Qt::UserRole, visible.key);
                ++shapeCount;
            }
            for (const auto& tag : model_->visibleTags()) {
                const Label* label = model_->label(tag.labelId);
                auto* item = new QListWidgetItem(
                    QStringLiteral("%1 · tag").arg(label ? label->name
                                                         : QStringLiteral("label")),
                    objectList_);
                item->setData(Qt::UserRole, model_->keyForTag(tag));
                ++tagCount;
            }
        }
    }
    if (objectCountLabel_) {
        const auto plural = [](int count) {
            return count == 1 ? QString() : QStringLiteral("s");
        };
        QString text = QStringLiteral("%1 object%2").arg(shapeCount).arg(plural(shapeCount));
        if (tagCount > 0) {
            text += QStringLiteral(" · %1 tag%2").arg(tagCount).arg(plural(tagCount));
        }
        text += QStringLiteral(" on this frame");
        objectCountLabel_->setText(text);
    }
    updateSelectionUi();
}

void JobWorkspace::updateSelectionUi()
{
    if (!model_) {
        return;
    }
    const QString key = selectedKey();
    const auto selected = model_->selection();
    {
        const QSignalBlocker blocker(objectList_);
        QListWidgetItem* current = nullptr;
        for (int row = 0; row < objectList_->count(); ++row) {
            auto* item = objectList_->item(row);
            const QString itemKey = item->data(Qt::UserRole).toString();
            item->setSelected(selected.contains(itemKey));
            if (itemKey == key) {
                current = item;
            }
        }
        objectList_->setCurrentItem(current, QItemSelectionModel::NoUpdate);
    }

    if (key.isEmpty()) {
        labelPanel_->clearObject();
        return;
    }

    const auto visible = model_->visibleShape(key);
    if (visible) {
        const Label* label = model_->label(visible->shape.labelId);
        const QString name = label ? label->name : QStringLiteral("label %1")
                                                .arg(visible->shape.labelId);
        QString summary = QStringLiteral("%1 · %2").arg(name, shapeTypeName(visible->shape.type));
        if (visible->fromTrack) {
            summary += QStringLiteral(" · track keyframe");
        }
        labelPanel_->showObject(key, visible->shape.labelId, visible->shape.attributes,
                                visible->shape.occluded, summary);
    } else if (key.startsWith(QLatin1Char('g'))) {
        for (const auto& tag : model_->visibleTags()) {
            if (model_->keyForTag(tag) == key) {
                const Label* label = model_->label(tag.labelId);
                labelPanel_->showObject(key, tag.labelId, tag.attributes, false,
                                        QStringLiteral("%1 · tag")
                                            .arg(label ? label->name
                                                       : QStringLiteral("label")));
                break;
            }
        }
    }
}

QString JobWorkspace::selectedKey() const
{
    if (!model_ || model_->selection().isEmpty()) {
        return {};
    }
    if (const auto* current = objectList_->currentItem()) {
        const QString key = current->data(Qt::UserRole).toString();
        if (model_->selection().contains(key)) {
            return key;
        }
    }
    return *std::min_element(model_->selection().cbegin(), model_->selection().cend());
}

void JobWorkspace::stepActiveLabel(int step)
{
    if (labels_.isEmpty()) {
        return;
    }
    const int current = labelPanel_->activeLabel();
    int index = 0;
    for (int i = 0; i < labels_.size(); ++i) {
        if (labels_[i].id == current) {
            index = i;
            break;
        }
    }
    const int count = static_cast<int>(labels_.size());
    index = ((index + step) % count + count) % count;

    const Label& next = labels_[index];
    labelPanel_->setActiveLabel(next.id);
    canvas_->setActiveLabel(next.id);
    setStatus(QStringLiteral("Active label: %1").arg(next.name));
}

void JobWorkspace::scheduleAutoKey(bool draw)
{
    QTimer* timer = draw ? autoDrawTimer_ : autoPasteTimer_;
    const QCheckBox* box = draw ? autoDrawBox_ : autoPasteBox_;
    const QSpinBox* spin = draw ? autoDrawDelaySpin_ : autoPasteDelaySpin_;
    if (!timer || !box || !spin || !box->isChecked()) {
        return;
    }
    // start() restarts a pending timer, so a burst of shapes produces one key
    // press per shape instead of several overlapping ones.
    timer->start(spin->value());
}

void JobWorkspace::dispatchAutoKey(Qt::Key key)
{
    QAction* action = key == Qt::Key_N ? newLabelAction_ : pasteLabelAction_;
    if (!action || !action->isEnabled() || isTextEditingFocused(this)) {
        return;
    }
    action->trigger();
}

void JobWorkspace::applyActionShortcuts()
{
    const QList<QAction*> actions{copyLabelAction_, pasteLabelAction_, saveAction_,
                                  rotateAction_, deleteAction_, previousFrameAction_,
                                  nextFrameAction_};
    const QStringList ids{QStringLiteral("copyLabel"), QStringLiteral("placeLabel"),
                          QStringLiteral("save"), QStringLiteral("rotate"),
                          QStringLiteral("delete"), QStringLiteral("previousFrame"),
                          QStringLiteral("nextFrame")};
    const QList<QStringList> defaults{{QStringLiteral("C")}, {QStringLiteral("V")},
                                      {QStringLiteral("S"), QKeySequence(QKeySequence::Save)
                                                               .toString(QKeySequence::PortableText)},
                                      {QStringLiteral("T")},
                                      {QKeySequence(QKeySequence::Delete)
                                           .toString(QKeySequence::PortableText)},
                                      {QStringLiteral("D")}, {QStringLiteral("F")}};
    for (int i = 0; i < actions.size(); ++i) {
        QList<QKeySequence> keys;
        QStringList names;
        for (const QString& value : Settings::instance().actionShortcuts(ids[i], defaults[i])) {
            const auto key = QKeySequence::fromString(value, QKeySequence::PortableText);
            if (!key.isEmpty()) {
                keys.append(key);
                names.append(key.toString(QKeySequence::NativeText));
            }
        }
        actions[i]->setShortcuts(keys);
        actions[i]->setToolTip(QStringLiteral("%1 (%2)").arg(actions[i]->text(),
                                                             names.join(QStringLiteral(" / "))));
    }
}

void JobWorkspace::showGuide()
{
    showGuideDialog();
}

void JobWorkspace::showGuideDialog()
{
    Settings::instance().setGuideSeen(true);
    Settings::instance().sync();

    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("CVAT Native guide"));
    dialog.setWindowIcon(makeIcon(Icon::Help));
    dialog.resize(820, 720);

    auto* root = new QVBoxLayout(&dialog);
    root->setContentsMargins(18, 16, 18, 14);
    root->setSpacing(10);

    auto* title = new QLabel(&dialog);
    title->setTextFormat(Qt::RichText);
    title->setText(QStringLiteral(
        "<div style=\"font-size:18pt; font-weight:700;\">Welcome to CVAT Native</div>"
        "<div>Version %1 · a fast desktop client for your CVAT server.</div>")
        .arg(QString::fromLatin1(CVATNATIVE_VERSION)));
    root->addWidget(title);

    auto* intro = new QLabel(QStringLiteral(
        "Open a job, pick a class, then draw on the frame. Changes stay on your computer "
        "until you press Save. The rows below show the icon, the keys and what each "
        "control does."), &dialog);
    intro->setWordWrap(true);
    root->addWidget(intro);

    auto* scroll = new QScrollArea(&dialog);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::StyledPanel);
    auto* body = new QWidget(scroll);
    auto* bodyLayout = new QVBoxLayout(body);
    bodyLayout->setContentsMargins(8, 8, 8, 8);
    bodyLayout->setSpacing(2);
    scroll->setWidget(body);
    root->addWidget(scroll, 1);

    const QString muted = palette().color(QPalette::PlaceholderText).name();
    const QString badge = palette().color(QPalette::AlternateBase).name();

    auto addSection = [body, bodyLayout](const QString& text) {
        auto* label = new QLabel(body);
        label->setTextFormat(Qt::RichText);
        label->setText(QStringLiteral(
            "<div style=\"font-size:11.5pt; font-weight:700; margin-top:12px;\">%1</div>")
            .arg(text.toHtmlEscaped()));
        bodyLayout->addWidget(label);
    };

    auto addRow = [body, bodyLayout, muted, badge](
                      Icon icon, const QString& name, const QString& keys,
                      const QString& description) {
        auto* row = new QWidget(body);
        auto* line = new QHBoxLayout(row);
        line->setContentsMargins(6, 3, 6, 3);
        line->setSpacing(10);

        auto* iconLabel = new QLabel(row);
        iconLabel->setFixedSize(26, 26);
        iconLabel->setPixmap(makeIcon(icon).pixmap(22, 22));
        iconLabel->setAlignment(Qt::AlignTop | Qt::AlignHCenter);
        line->addWidget(iconLabel, 0, Qt::AlignTop);

        auto* text = new QLabel(row);
        text->setTextFormat(Qt::RichText);
        text->setWordWrap(true);
        QString keyBadge;
        if (!keys.isEmpty()) {
            keyBadge = QStringLiteral(
                "&nbsp;&nbsp;<span style=\"font-family:monospace; font-weight:600; "
                "background-color:%1; padding:1px 5px;\">%2</span>")
                .arg(badge, keys.toHtmlEscaped());
        }
        text->setText(QStringLiteral(
            "<span style=\"font-weight:600;\">%1</span>%2<br>"
            "<span style=\"color:%3;\">%4</span>")
            .arg(name.toHtmlEscaped(), keyBadge, muted, description.toHtmlEscaped()));
        line->addWidget(text, 1);
        bodyLayout->addWidget(row);
    };

    auto addKeyRow = [body, bodyLayout, muted, badge](
                         const QString& keys, const QString& description) {
        auto* row = new QWidget(body);
        auto* line = new QHBoxLayout(row);
        line->setContentsMargins(42, 2, 6, 2);
        line->setSpacing(10);
        auto* keyLabel = new QLabel(row);
        keyLabel->setTextFormat(Qt::RichText);
        keyLabel->setText(QStringLiteral(
            "<span style=\"font-family:monospace; font-weight:600; background-color:%1; "
            "padding:1px 5px;\">%2</span>").arg(badge, keys.toHtmlEscaped()));
        keyLabel->setMinimumWidth(150);
        line->addWidget(keyLabel, 0, Qt::AlignTop);
        auto* text = new QLabel(description, row);
        text->setWordWrap(true);
        text->setStyleSheet(QStringLiteral("color: %1;").arg(muted));
        line->addWidget(text, 1);
        bodyLayout->addWidget(row);
    };

    addSection(QStringLiteral("Toolbar"));

    addRow(Icon::Back, QStringLiteral("Back"), QStringLiteral("Alt+Left"),
           QStringLiteral("Return to the job dashboard."));
    addRow(Icon::Update, QStringLiteral("Refresh"), QString(),
           QStringLiteral("Reload this job, its labels and its annotations from the server."));
    addRow(Icon::Save, QStringLiteral("Save"), QStringLiteral("Ctrl+S"),
           QStringLiteral("Upload the current frame's changes to the CVAT server."));
    addRow(Icon::Pointer, QStringLiteral("Select"), QStringLiteral("Q"),
           QStringLiteral("Select labels; drag to move, drag a square handle to resize, or "
                          "drag the round grip to rotate."));
    addRow(Icon::SelectionBox, QStringLiteral("Selection box"), QStringLiteral("E"),
           QStringLiteral("Drag a rectangle to select several labels. Hold Ctrl to add to "
                          "the current selection."));
    addRow(Icon::Box, QStringLiteral("Draw"), QStringLiteral("N or R"),
           QStringLiteral("Draw a rectangle with the active class. Choose the class first."));
    addRow(Icon::Tag, QStringLiteral("Change class"), QStringLiteral("L"),
           QStringLiteral("Choose the active class, or create a new class for this job."));
    addRow(Icon::Layers, QStringLiteral("Bridge tools"), QString(),
           QStringLiteral("Copy/paste annotations, grow or shrink rectangles, move "
                          "annotations, relabel, and delete."));
    addRow(Icon::Undo, QStringLiteral("Undo"), QStringLiteral("Ctrl+Z"),
           QStringLiteral("Step backwards through your edits."));
    addRow(Icon::Redo, QStringLiteral("Redo"), QStringLiteral("Ctrl+Shift+Z"),
           QStringLiteral("Reapply an edit you undone."));
    addRow(Icon::Rotate, QStringLiteral("Rotate"), QStringLiteral("T"),
           QStringLiteral("Rotate selected boxes 15° clockwise. Hold Shift for "
                          "counter-clockwise."));
    addRow(Icon::Trash, QStringLiteral("Delete"), QStringLiteral("Del"),
           QStringLiteral("Delete the selected labels on this frame."));
    addRow(Icon::Previous, QStringLiteral("Previous page"), QStringLiteral("D"),
           QStringLiteral("Go to the previous frame. The page counter sits between the "
                          "Previous and Next buttons."));
    addRow(Icon::Next, QStringLiteral("Next page"), QStringLiteral("F"),
           QStringLiteral("Go to the next frame."));
    addRow(Icon::ZoomIn, QStringLiteral("Zoom in"), QString(),
           QStringLiteral("Zoom the canvas in around its centre."));
    addRow(Icon::ZoomOut, QStringLiteral("Zoom out"), QString(),
           QStringLiteral("Zoom the canvas out."));
    addRow(Icon::FitView, QStringLiteral("Fit"), QString(),
           QStringLiteral("Fit the whole frame in the window."));
    addRow(Icon::Crosshair, QStringLiteral("Guides"), QString(),
           QStringLiteral("Toggle the crosshair guides that follow the pointer."));
    addRow(Icon::Sidebar, QStringLiteral("Sidebar"), QString(),
           QStringLiteral("Show or hide the labels, auto actions and object list."));
    addRow(Icon::Help, QStringLiteral("Guide"), QStringLiteral("F1"),
           QStringLiteral("Open this guide at any time."));

    addSection(QStringLiteral("On the canvas"));

    addRow(Icon::Pointer, QStringLiteral("Move"), QStringLiteral("Drag"),
           QStringLiteral("Drag a selected label to move it."));
    addRow(Icon::Pointer, QStringLiteral("Resize"), QStringLiteral("Drag a handle"),
           QStringLiteral("Drag one of the eight square handles. Rotated boxes keep "
                          "their angle while resizing."));
    addRow(Icon::Rotate, QStringLiteral("Rotate"), QStringLiteral("Drag the round grip"),
           QStringLiteral("Drag the round handle above a selected box. Hold Shift to "
                          "snap to 15° steps."));
    addRow(Icon::SelectionBox, QStringLiteral("Multi-select"), QStringLiteral("Ctrl+click"),
           QStringLiteral("Add or remove individual labels from the selection."));
    addRow(Icon::SelectionBox, QStringLiteral("Area select"),
           QStringLiteral("E then drag"),
           QStringLiteral("Turn on Selection box, then drag over several labels."));
    addRow(Icon::Pointer, QStringLiteral("Pan"),
           QStringLiteral("Middle-drag or Space+drag"),
           QStringLiteral("Move around a zoomed frame."));
    addRow(Icon::ZoomIn, QStringLiteral("Zoom"), QStringLiteral("Mouse wheel"),
           QStringLiteral("Zoom around the pointer."));
    addRow(Icon::Tag, QStringLiteral("Class search"), QStringLiteral("Right-click"),
           QStringLiteral("Right-click a label to search its class, rotate it, or open "
                          "the bridge actions."));

    addSection(QStringLiteral("Footer and settings"));

    addRow(Icon::Pointer, QStringLiteral("Page box"), QStringLiteral("Enter"),
           QStringLiteral("Type a page number in the footer and press Enter to jump there."));
    addRow(Icon::Tag, QStringLiteral("Bind keys…"), QString(),
           QStringLiteral("Choose the class for each Ctrl/Alt+number key and the class "
                          "used for tags."));
    addRow(Icon::Settings, QStringLiteral("Action shortcuts…"), QString(),
           QStringLiteral("Rebind Copy label, Place label, Save, Rotate, Delete, Previous "
                          "page and Next page."));

    addSection(QStringLiteral("Keyboard shortcuts"));

    addKeyRow(QStringLiteral("Ctrl+Z / Ctrl+Shift+Z"), QStringLiteral("Undo / redo."));
    addKeyRow(QStringLiteral("Ctrl+C / Ctrl+V"),
              QStringLiteral("Copy / paste the selected annotations on this frame."));
    addKeyRow(QStringLiteral("C / V"),
              QStringLiteral("Copy a label's class and size / place it on the frame."));
    addKeyRow(QStringLiteral("Shift+L"),
              QStringLiteral("Change the class of selected labels without touching their "
                             "geometry."));
    addKeyRow(QStringLiteral("[ / ]"), QStringLiteral("Previous / next class."));
    addKeyRow(QStringLiteral("Ctrl+number"),
              QStringLiteral("Change the selected labels' class, or set the active class "
                             "when nothing is selected."));
    addKeyRow(QStringLiteral("Alt+number"),
              QStringLiteral("Same as Ctrl+number, using the Alt-bound classes."));
    addKeyRow(QStringLiteral("Ctrl+Shift+number"),
              QStringLiteral("Add a tag of the Alt-bound class on this frame."));
    addKeyRow(QStringLiteral("Ctrl+G"), QStringLiteral("Jump to a frame number."));
    addKeyRow(QStringLiteral("D / F"), QStringLiteral("Previous / next page."));
    addKeyRow(QStringLiteral("F11"), QStringLiteral("Toggle fullscreen."));
    addKeyRow(QStringLiteral("Alt+Left"), QStringLiteral("Back to the dashboard."));

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    auto* bindButton = buttons->addButton(QStringLiteral("Bind keys…"),
                                          QDialogButtonBox::ActionRole);
    auto* shortcutButton = buttons->addButton(QStringLiteral("Action shortcuts…"),
                                              QDialogButtonBox::ActionRole);
    connect(bindButton, &QPushButton::clicked, &dialog, [this, &dialog]() {
        dialog.accept();
        QTimer::singleShot(0, this, [this]() { showHotkeyDialog(); });
    });
    connect(shortcutButton, &QPushButton::clicked, &dialog, [this, &dialog]() {
        dialog.accept();
        QTimer::singleShot(0, this, [this]() { showActionShortcuts(); });
    });
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    root->addWidget(buttons);

    dialog.exec();
}

void JobWorkspace::showActionShortcuts()
{
    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("Action shortcuts"));
    auto* layout = new QFormLayout(&dialog);
    auto* hint = new QLabel(QStringLiteral("Set one shortcut per action. The second is optional."), &dialog);
    hint->setWordWrap(true);
    layout->addRow(hint);

    const QList<QAction*> actions{copyLabelAction_, pasteLabelAction_, saveAction_,
                                  rotateAction_, deleteAction_, previousFrameAction_,
                                  nextFrameAction_};
    const QStringList ids{QStringLiteral("copyLabel"), QStringLiteral("placeLabel"),
                          QStringLiteral("save"), QStringLiteral("rotate"),
                          QStringLiteral("delete"), QStringLiteral("previousFrame"),
                          QStringLiteral("nextFrame")};
    QList<QList<QKeySequenceEdit*>> rows;
    for (auto* action : actions) {
        auto* row = new QHBoxLayout;
        QList<QKeySequenceEdit*> editors;
        for (int slot = 0; slot < 2; ++slot) {
            auto* editor = new QKeySequenceEdit(action->shortcuts().value(slot), &dialog);
            editor->setMaximumSequenceLength(1);
            editor->setClearButtonEnabled(true);
            editor->setAccessibleName(QStringLiteral("%1 shortcut %2").arg(action->text()).arg(slot + 1));
            row->addWidget(editor);
            editors.append(editor);
        }
        rows.append(editors);
        layout->addRow(action->text(), row);
    }

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dialog);
    layout->addRow(buttons);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, [&]() {
        QSet<QKeySequence> used;
        for (auto* action : window()->findChildren<QAction*>()) {
            if (!actions.contains(action)) {
                for (const auto& key : action->shortcuts()) {
                    used.insert(key);
                }
            }
        }

        QList<QStringList> bindings;
        for (int i = 0; i < rows.size(); ++i) {
            QStringList row;
            for (auto* editor : rows[i]) {
                const auto key = editor->keySequence();
                if (key.isEmpty()) {
                    continue;
                }
                if (used.contains(key)) {
                    QMessageBox::warning(&dialog, QStringLiteral("Shortcut already in use"),
                                         QStringLiteral("Choose a different shortcut for %1.")
                                             .arg(key.toString(QKeySequence::NativeText)));
                    return;
                }
                used.insert(key);
                row.append(key.toString(QKeySequence::PortableText));
            }
            if (row.isEmpty()) {
                QMessageBox::warning(&dialog, QStringLiteral("Shortcut required"),
                                     QStringLiteral("Set at least one shortcut for %1.")
                                         .arg(actions[i]->text()));
                return;
            }
            bindings.append(row);
        }

        auto& settings = Settings::instance();
        for (int i = 0; i < ids.size(); ++i) {
            settings.setActionShortcuts(ids[i], bindings[i]);
        }
        settings.sync();
        applyActionShortcuts();
        dialog.accept();
    });
    dialog.exec();
}

void JobWorkspace::showHotkeyDialog()
{
    if (labels_.isEmpty()) {
        setStatus(QStringLiteral("Open a job with labels before binding number keys"), true);
        return;
    }

    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("Number-key bindings"));
    dialog.resize(660, 520);

    auto* root = new QVBoxLayout(&dialog);
    root->setContentsMargins(16, 14, 16, 14);
    root->setSpacing(12);

    auto* legend = new QLabel(
        QStringLiteral("<span style=\"color:#4c9aff;font-weight:600;\">Ctrl</span> and "
                       "<span style=\"color:#b46cf0;font-weight:600;\">Alt</span> change the "
                       "class of the selection (or the active class) &nbsp;·&nbsp; "
                       "Ctrl+Shift+number adds the Alt-bound tag."), &dialog);
    legend->setWordWrap(true);
    root->addWidget(legend);

    const QVector<int> digits{1, 2, 3, 4, 5, 6, 7, 8, 9, 0};
    QVector<QComboBox*> ctrlCombos;
    QVector<QComboBox*> altCombos;

    auto colorIcon = [](const QString& color) {
        QPixmap pixel(12, 12);
        pixel.fill(QColor(color));
        return QIcon(pixel);
    };
    const auto defaultId = [this](int digit) {
        const int index = digit == 0 ? 9 : digit - 1;
        return index < labels_.size() ? labels_[index].id : -1;
    };
    auto fillCombo = [this, &colorIcon](QComboBox* combo, int bound, int fallback) {
        const auto* label = model_->label(fallback);
        combo->addItem(label ? QStringLiteral("Use label order (%1)").arg(label->name)
                             : QStringLiteral("Use label order"), -1);
        for (const Label& label : labels_) {
            combo->addItem(colorIcon(label.color), label.name, label.id);
        }
        combo->setCurrentIndex(std::max(0, combo->findData(bound)));
    };

    auto makeColumn = [&](const QString& title, const QString& description,
                          bool isAlt, QVector<QComboBox*>& combos) {
        auto* group = new QGroupBox(title, &dialog);
        auto* groupLayout = new QVBoxLayout(group);
        groupLayout->setContentsMargins(12, 8, 12, 10);
        groupLayout->setSpacing(8);

        auto* desc = new QLabel(description, group);
        desc->setWordWrap(true);
        desc->setStyleSheet(QStringLiteral("color: #888;"));
        groupLayout->addWidget(desc);

        auto* form = new QFormLayout;
        form->setLabelAlignment(Qt::AlignRight);
        form->setHorizontalSpacing(10);
        form->setVerticalSpacing(4);
        for (int digit : digits) {
            auto* combo = new QComboBox(group);
            const int saved = isAlt ? Settings::instance().altHotkeyLabel(digit)
                                    : Settings::instance().ctrlHotkeyLabel(digit);
            fillCombo(combo, saved, defaultId(digit));
            form->addRow(QString::number(digit), combo);
            combos.push_back(combo);
        }
        groupLayout->addLayout(form);
        return group;
    };

    auto* columns = new QHBoxLayout;
    columns->setSpacing(14);
    columns->addWidget(makeColumn(
        QStringLiteral("Ctrl + number"),
        QStringLiteral("Relabel selected object(s), or pick the active class when nothing is selected."),
        false, ctrlCombos));
    columns->addWidget(makeColumn(
        QStringLiteral("Alt + number"),
        QStringLiteral("Change the class of the selected label(s), or pick the active class "
                       "when nothing is selected. Ctrl+Shift+number adds a tag of this class."),
        true, altCombos));
    root->addLayout(columns, 1);

    auto* buttons = new QDialogButtonBox(&dialog);
    auto* reset = buttons->addButton(QDialogButtonBox::RestoreDefaults);
    reset->setText(QStringLiteral("Reset both to first ten classes"));
    buttons->addButton(QDialogButtonBox::Cancel);
    buttons->addButton(QDialogButtonBox::Ok);
    root->addWidget(buttons);

    connect(reset, &QPushButton::clicked, &dialog, [&]() {
        for (int i = 0; i < digits.size(); ++i) {
            ctrlCombos[i]->setCurrentIndex(0);
            altCombos[i]->setCurrentIndex(0);
        }
    });
    connect(buttons, &QDialogButtonBox::accepted, &dialog, [&]() {
        for (int i = 0; i < digits.size(); ++i) {
            Settings::instance().setCtrlHotkeyLabel(digits[i], ctrlCombos[i]->currentData().toInt());
            Settings::instance().setAltHotkeyLabel(digits[i], altCombos[i]->currentData().toInt());
        }
        Settings::instance().sync();
        setStatus(QStringLiteral("Ctrl and Alt number bindings saved"));
        dialog.accept();
    });
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    dialog.exec();
}

const Label* JobWorkspace::labelForNumberShortcut(int digit, bool altBinding) const
{
    int labelId = altBinding ? Settings::instance().altHotkeyLabel(digit)
                             : Settings::instance().ctrlHotkeyLabel(digit);
    if (labelId < 0 || std::none_of(labels_.cbegin(), labels_.cend(),
                                    [labelId](const Label& label) { return label.id == labelId; })) {
        // Bindings from another job fall back to this job's label order.
        const int index = digit == 0 ? 9 : digit - 1;
        if (index >= 0 && index < labels_.size()) {
            labelId = labels_[index].id;
        }
    }
    const auto found = std::find_if(labels_.cbegin(), labels_.cend(),
                                    [labelId](const Label& item) { return item.id == labelId; });
    return found == labels_.cend() ? nullptr : &*found;
}

void JobWorkspace::applyLabelShortcut(int digit, LabelShortcutMode mode)
{
    if (!model_) {
        return;
    }
    const bool addTag = mode == LabelShortcutMode::Tag;
    const bool altBinding = mode != LabelShortcutMode::Ctrl;
    const QString modifier = altBinding ? QStringLiteral("Alt") : QStringLiteral("Ctrl");

    const auto* found = labelForNumberShortcut(digit, altBinding);
    if (!found) {
        setStatus(QStringLiteral("No class from this job is bound to %1+%2 — use Bind keys in the footer")
                      .arg(modifier).arg(digit), true);
        return;
    }
    const Label& label = *found;
    if (addTag) {
        if (!annotationsLoaded_) {
            setStatus(QStringLiteral("Wait for annotations to load before adding a tag"), true);
            return;
        }
        Tag tag;
        tag.labelId = label.id;
        model_->addTag(tag);
        const QString msg = QStringLiteral("Added tag '%1' on frame %2; save to sync")
                                .arg(label.name).arg(model_->currentFrame());
        setStatus(msg);
        showToast(QStringLiteral("✓ ") + msg, false, 2500);
        return;
    }

    if (!model_->selection().isEmpty()) {
        if (changeSelectionLabel(label.id) == 0) {
            setStatus(QStringLiteral("Selected object(s) already use '%1'").arg(label.name));
        }
        return;
    }

    labelPanel_->setActiveLabel(label.id);
    canvas_->setActiveLabel(label.id);
    setStatus(QStringLiteral("Active class: %1 — press N to add a new object").arg(label.name));
}

void JobWorkspace::copyLabel()
{
    if (!model_) {
        return;
    }

    const auto selection = model_->selection();
    if (selection.isEmpty()) {
        setStatus(QStringLiteral("Select a label first to copy its class and dimensions"), true);
        showToast(QStringLiteral("✕ Select a label first to copy"), true);
        return;
    }

    // Multi-label mode (or simply more than one selected label) copies every
    // selected shape as a group that keeps the original layout on paste.
    if (selection.size() > 1 || Settings::instance().multiLabelCopy()) {
        struct Entry {
            CopiedTemplate tmpl;
            QRectF box;
        };
        QVector<Entry> entries;
        // One visible snapshot for the whole selection. Tags have no copyable
        // geometry, so only visible shapes are considered.
        for (const auto& visible : model_->visibleShapes()) {
            if (!selection.contains(visible.key)) {
                continue;
            }
            const Shape& shape = visible.shape;
            const QRectF box = Geometry::shapeBounds(shape).toRectF();
            entries.push_back({templateFromShape(shape, model_->label(shape.labelId), box, QPointF()), box});
        }
        if (entries.isEmpty()) {
            setStatus(QStringLiteral("Select visible labels to copy"), true);
            showToast(QStringLiteral("✕ Select visible labels to copy"), true);
            return;
        }
        QRectF all = entries.first().box;
        for (const auto& entry : entries) {
            all = all.united(entry.box);
        }
        const QPointF anchor = all.center();
        copiedTemplates_.clear();
        for (auto& entry : entries) {
            entry.tmpl.offset = entry.box.center() - anchor;
            copiedTemplates_.push_back(entry.tmpl);
        }
        copiedTemplate_ = copiedTemplates_.first();
        copiedLabelId_ = copiedTemplate_.labelId;
        const QString msg = QStringLiteral("Copied %1 labels — use Place label to place them together")
                                .arg(copiedTemplates_.size());
        setStatus(msg);
        showToast(msg);
        return;
    }

    const QString key = selectedKey();
    if (key.isEmpty()) {
        setStatus(QStringLiteral("Select a label first to copy its class and dimensions"), true);
        showToast(QStringLiteral("✕ Select a label first to copy"), true);
        return;
    }

    const auto visible = model_->visibleShape(key);
    if (!visible) {
        setStatus(QStringLiteral("Select a visible shape to copy its class and dimensions"), true);
        showToast(QStringLiteral("✕ Select a visible shape to copy"), true);
        return;
    }

    const Shape& shape = visible->shape;
    const Label* label = model_->label(shape.labelId);
    // Use the shape's own centre as the anchor so a single label always starts
    // centred on the crosshair. Building a fresh template also discards any
    // group offset left by an earlier multi-label copy.
    const QRectF box = Geometry::shapeBounds(shape).toRectF();
    copiedTemplate_ = templateFromShape(shape, label, box, box.center());
    copiedLabelId_ = shape.labelId;
    copiedTemplates_ = {copiedTemplate_};

    const QString msg = QStringLiteral("Copied %1 [%2 × %3 px] — use Place label")
        .arg(copiedTemplate_.labelName)
        .arg(static_cast<int>(std::round(copiedTemplate_.width)))
        .arg(static_cast<int>(std::round(copiedTemplate_.height)));
    setStatus(msg);
}

void JobWorkspace::pasteLabel()
{
    if (!model_ || (!copiedTemplate_.valid && copiedTemplates_.isEmpty())) {
        setStatus(QStringLiteral("No copied label. Select an object and use Copy label first"), true);
        showToast(QStringLiteral("✕ No copied label. Press C on a label first"), true);
        return;
    }

    // Pasting must not change the active class, otherwise the next shape drawn
    // with N would inherit the pasted label's class instead of the one the user
    // had selected before copying. Templates keep their own label ids.
    if (copiedTemplates_.size() > 1) {
        canvas_->startGroupPlacement(copiedTemplates_);
        const QString msg = QStringLiteral("Placing %1 labels — click to place onto image (Esc to cancel)")
                                .arg(copiedTemplates_.size());
        setStatus(msg);
        showToast(msg);
        return;
    }

    const CopiedTemplate tmpl = copiedTemplates_.isEmpty() ? copiedTemplate_ : copiedTemplates_.first();
    canvas_->startTemplatePlacement(tmpl);
    const QString msg = QStringLiteral("Placing %1 [%2 × %3 px] — click to place onto image (Esc to cancel)")
        .arg(tmpl.labelName)
        .arg(static_cast<int>(std::round(tmpl.width)))
        .arg(static_cast<int>(std::round(tmpl.height)));
    setStatus(msg);
    showToast(msg);
}

void JobWorkspace::copyAnnotations()
{
    if (!model_ || model_->selection().isEmpty()) {
        setStatus(QStringLiteral("Select annotations to copy"), true);
        return;
    }
    QJsonArray shapes;
    QJsonArray bridgeClip;
    const QSet<QString> selection = model_->selection();
    // Resolve the whole selection from one visible-shape snapshot. Calling
    // visibleShape() per key rebuilt the full visible list for every selected
    // annotation, which made copying a large selection take seconds.
    for (const auto& visible : model_->visibleShapes()) {
        if (!selection.contains(visible.key)) {
            continue;
        }
        Shape shape = visible.shape;
        shape.id.reset();
        shape.frame = model_->currentFrame();
        shapes.push_back(shape.toJson());
        QJsonObject bridgeShape;
        const Label* label = model_->label(shape.labelId);
        bridgeShape.insert(QStringLiteral("labelId"), shape.labelId);
        bridgeShape.insert(QStringLiteral("labelName"), label ? label->name : QString());
        bridgeShape.insert(QStringLiteral("shapeType"), shape.type);
        QJsonArray points;
        for (const double point : shape.points) {
            points.push_back(point);
        }
        bridgeShape.insert(QStringLiteral("points"), points);
        bridgeShape.insert(QStringLiteral("occluded"), shape.occluded);
        bridgeShape.insert(QStringLiteral("zOrder"), shape.zOrder);
        bridgeShape.insert(QStringLiteral("rotation"), shape.rotation);
        QJsonObject attributes;
        for (const auto& attribute : shape.attributes) {
            attributes.insert(QString::number(attribute.specId), attribute.value);
        }
        bridgeShape.insert(QStringLiteral("attributes"), attributes);
        bridgeShape.insert(QStringLiteral("source"), shape.source);
        bridgeClip.push_back(bridgeShape);
    }
    if (shapes.isEmpty()) {
        setStatus(QStringLiteral("Only visible shapes can be copied"), true);
        return;
    }
    QJsonObject payload;
    payload.insert(QStringLiteral("v"), 1);
    payload.insert(QStringLiteral("job_id"), job_.id);
    payload.insert(QStringLiteral("frame"), model_->currentFrame());
    payload.insert(QStringLiteral("clip"), bridgeClip);
    payload.insert(QStringLiteral("shapes"), shapes);
    QGuiApplication::clipboard()->setText(
        QString::fromUtf8(QJsonDocument(payload).toJson(QJsonDocument::Compact)));
    setStatus(QStringLiteral("Copied %1 annotation(s)").arg(shapes.size()));
}

void JobWorkspace::pasteAnnotations()
{
    if (!model_) {
        return;
    }
    const QJsonDocument document = QJsonDocument::fromJson(
        QGuiApplication::clipboard()->text().toUtf8());
    if (!document.isObject() || document.object().value(QStringLiteral("v")).toInt() != 1) {
        setStatus(QStringLiteral("Clipboard does not contain native annotations"), true);
        return;
    }
    QJsonArray rawShapes = document.object().value(QStringLiteral("shapes")).toArray();
    if (rawShapes.isEmpty()) {
        for (const auto& value : document.object().value(QStringLiteral("clip")).toArray()) {
            const QJsonObject source = value.toObject();
            QJsonObject converted;
            int labelId = source.value(QStringLiteral("labelId")).toInt();
            const QString labelName = source.value(QStringLiteral("labelName")).toString();
            if (!model_->label(labelId)) {
                for (const auto& label : labels_) {
                    if (label.name.compare(labelName, Qt::CaseInsensitive) == 0) {
                        labelId = label.id;
                        break;
                    }
                }
            }
            converted.insert(QStringLiteral("label_id"), labelId);
            converted.insert(QStringLiteral("type"), source.value(QStringLiteral("shapeType")));
            converted.insert(QStringLiteral("points"), source.value(QStringLiteral("points")));
            converted.insert(QStringLiteral("occluded"), source.value(QStringLiteral("occluded")));
            converted.insert(QStringLiteral("z_order"), source.value(QStringLiteral("zOrder")));
            converted.insert(QStringLiteral("rotation"), source.value(QStringLiteral("rotation")));
            converted.insert(QStringLiteral("source"), source.value(QStringLiteral("source")));
            rawShapes.push_back(converted);
        }
    }
    // Every pasted shape becomes a placement template. Offsets are measured
    // from the centre of the whole group, so the layout survives placement.
    struct Entry {
        Shape shape;
        QRectF box;
    };
    QVector<Entry> entries;
    int skipped = 0;
    for (const auto& value : rawShapes) {
        Shape shape = Shape::fromJson(value.toObject());
        if (!model_->label(shape.labelId) || shape.points.size() < 2) {
            ++skipped;
            continue;
        }
        entries.push_back({shape, Geometry::shapeBounds(shape).toRectF()});
    }
    if (entries.isEmpty()) {
        setStatus(QStringLiteral("No clipboard annotations matched this job's labels"), true);
        return;
    }

    QRectF all = entries.first().box;
    for (const auto& entry : entries) {
        all = QRectF(QPointF(std::min(all.left(), entry.box.left()), std::min(all.top(), entry.box.top())),
                     QPointF(std::max(all.right(), entry.box.right()), std::max(all.bottom(), entry.box.bottom())));
    }
    const QPointF anchor = all.center();

    QVector<CopiedTemplate> group;
    for (const auto& entry : entries) {
        group.push_back(templateFromShape(entry.shape, model_->label(entry.shape.labelId),
                                          entry.box, anchor));
    }

    // Keep the previously active class selected; the pasted group keeps its own
    // per-shape label ids, so the next shape drawn with N stays on that class.
    canvas_->startGroupPlacement(group);
    setStatus(QStringLiteral("Placing %1 annotation(s)%2 — click to place (Esc to cancel)")
                  .arg(group.size())
                  .arg(skipped ? QStringLiteral(", %1 skipped").arg(skipped) : QString()));
}

void JobWorkspace::cancelDetection()
{
    selectingDoorRegion_ = false;
    if (doorDetector_) doorDetector_->close();
    ++detectionGeneration_;
    resumeDetection_ = false;
    if (detectorProcess_) {
        detectorProcess_->kill();
    }
    if (canvas_->tool() == CanvasTool::AutoAnnotate) {
        activateTool(CanvasTool::Select);
    }
}

void JobWorkspace::showDoorDetector()
{
    if (doorDetector_) { doorDetector_->show(); doorDetector_->raise(); return; }
    if (!annotationsLoaded_ || displayedFrame_ != requestedFrame_ || canvas_->frameImage().isNull()) {
        showToast(QStringLiteral("Detection is unavailable on this frame"), true, 4000);
        return;
    }
    auto* dialog = new DoorDetectorDialog(canvas_, model_, labels_, displayedFrame_, this);
    doorDetector_ = dialog;
    connect(dialog, &DoorDetectorDialog::selectRegionRequested, this, [this]() {
        selectingDoorRegion_ = true;
        activateTool(CanvasTool::AutoAnnotate);
        setStatus(QStringLiteral("Draw a detection area; press Esc to cancel"));
    });
    connect(dialog, &QObject::destroyed, this, [this]() {
        selectingDoorRegion_ = false;
        if (canvas_->tool() == CanvasTool::AutoAnnotate) activateTool(CanvasTool::Select);
        canvas_->setSuggestionBoxes({});
    });
    dialog->show();
}

void JobWorkspace::detectRegion(const QImage& crop, const QRect& region)
{
    const int labelId = autoAnnotationLabel_;
    const auto* label = model_->label(labelId);
    if (!label || !annotationsLoaded_ || displayedFrame_ != requestedFrame_ ||
        !autoAnnotateAction_->isEnabled()) {
        showToast(QStringLiteral("Detection is unavailable on this frame"), true, 4000);
        return;
    }

    QByteArray png;
    QBuffer buffer(&png);
    const bool doors = autoAnnotationMode_ == QStringLiteral("doors");
    QFile script(doors ? QStringLiteral(":/detect_doors.py") : QStringLiteral(":/detect_dimensions.py"));
    if (!buffer.open(QIODevice::WriteOnly) || !crop.save(&buffer, "PNG") ||
        !script.open(QIODevice::ReadOnly)) {
        showToast(QStringLiteral("Could not prepare the detection request"), true, 4000);
        return;
    }

    const QByteArray detectorScript = script.readAll();
    QStringList detectorArguments;
    if (doors) {
        for (const auto& name : {QStringLiteral("single"), QStringLiteral("double"),
                                 QStringLiteral("double-upright"), QStringLiteral("double-wide"),
                                 QStringLiteral("steep"), QStringLiteral("wall")}) {
            QFile exemplar(QStringLiteral(":/door_templates/%1.png").arg(name));
            if (!exemplar.open(QIODevice::ReadOnly)) {
                showToast(QStringLiteral("Could not load the door templates"), true, 4000);
                return;
            }
            detectorArguments.append(QString::fromLatin1(exemplar.readAll().toBase64()));
        }
    } else {
        detectorArguments.append(autoAnnotationMode_);
    }
    QByteArray input = detectorInput(detectorScript, detectorArguments, png);
    QStringList arguments{QStringLiteral("-c"), detectorBootstrap()};

    const QString labelName = label->name;
    const auto generation = detectionGeneration_;
    const QRectF frameBounds(canvas_->frameBounds());
    resumeDetection_ = continuousDetection_;
    auto* process = new QProcess(this);
    detectorProcess_ = process;
    auto* timeout = new QTimer(process);
    timeout->setSingleShot(true);
    autoAnnotateAction_->setEnabled(false);
    setStatus(QStringLiteral("Detecting '%1'…").arg(labelName));

    connect(timeout, &QTimer::timeout, process, [process]() { process->kill(); });
    connect(process, &QProcess::started, process, [process, input = std::move(input)]() {
        process->write(input);
        process->closeWriteChannel();
    });
    connect(process, &QProcess::errorOccurred, this, [this, process, generation](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            detectorProcess_ = nullptr;
            autoAnnotateAction_->setEnabled(true);
            if (generation == detectionGeneration_) {
                setStatus(QStringLiteral("Detection failed"), true);
                showToast(QStringLiteral("Could not start the detector: %1. Check the Python path in CVAT_NATIVE_DETECTOR_PYTHON.")
                              .arg(process->errorString()),
                          true, 6500);
            }
            process->deleteLater();
        }
    });
    connect(process, &QProcess::finished, this,
            [this, process, timeout, generation, labelId, labelName, region, frameBounds]
            (int code, QProcess::ExitStatus status) {
        const bool timedOut = !timeout->isActive();
        timeout->stop();
        detectorProcess_ = nullptr;
        autoAnnotateAction_->setEnabled(true);
        process->deleteLater();
        if (generation != detectionGeneration_) {
            return;
        }
        const auto* currentLabel = model_->label(labelId);
        if (!annotationsLoaded_ || !currentLabel || currentLabel->name != labelName) {
            return;
        }

        if (code != 0 || status != QProcess::NormalExit) {
            const auto details = QString::fromUtf8(process->readAllStandardError()).trimmed();
            const auto reason = details.section(QLatin1Char('\n'), -1).left(240);
            setStatus(QStringLiteral("Detection failed"), true);
            showToast(timedOut ? QStringLiteral("Detection timed out")
                               : QStringLiteral("Detection failed. %1").arg(reason),
                      true, 6500);
            return;
        }

        const auto output = QJsonDocument::fromJson(process->readAllStandardOutput());
        if (!output.isArray()) {
            showToast(QStringLiteral("The detector returned an invalid response"), true, 4000);
            return;
        }
        if (std::exchange(resumeDetection_, false)) {
            activateTool(CanvasTool::AutoAnnotate);
        }
        const bool drawAgain = canvas_->tool() == CanvasTool::AutoAnnotate;
        if (output.array().isEmpty()) {
            const auto message = QStringLiteral("No match for '%1' in the selected area").arg(labelName);
            setStatus(drawAgain ? message + QStringLiteral(" · Draw another region (Esc to stop)") : message);
            showToast(message, false, 4000);
            return;
        }

        const QRectF cropBounds(0, 0, region.width(), region.height());
        QVector<Shape> shapes;
        for (const auto& value : output.array()) {
            const auto points = value.toArray();
            if (points.size() != 4) {
                continue;
            }
            QVector<double> coordinates;
            for (const auto& point : points) {
                if (point.isDouble() && std::isfinite(point.toDouble())) {
                    coordinates.push_back(point.toDouble());
                }
            }
            if (coordinates.size() != 4) {
                continue;
            }
            const QRectF box = QRectF(QPointF(coordinates[0], coordinates[1]),
                                      QPointF(coordinates[2], coordinates[3])).intersected(cropBounds)
                                  .translated(region.topLeft()).intersected(frameBounds);
            if (box.isEmpty()) {
                continue;
            }

            Shape shape;
            shape.labelId = labelId;
            shape.type = QStringLiteral("rectangle");
            shape.source = QStringLiteral("auto");
            shape.points = {box.left(), box.top(), box.right(), box.bottom()};
            shapes.push_back(std::move(shape));
        }
        if (shapes.isEmpty()) {
            showToast(QStringLiteral("The detector returned no usable boxes"), true, 4000);
            return;
        }
        model_->addShapes(shapes);
        const auto message = QStringLiteral("Detected %1 × '%2'").arg(shapes.size()).arg(labelName);
        setStatus(drawAgain ? message + QStringLiteral(" · Draw another region (Esc to stop)") : message);
    });

    auto python = qEnvironmentVariable("CVAT_NATIVE_DETECTOR_PYTHON");
    if (python.isEmpty()) {
        python = bundledDetectorPath(QCoreApplication::applicationDirPath());
        if (!python.isEmpty()) arguments.clear();
    }
    if (python.isEmpty()) {
#ifdef Q_OS_WIN
        const auto relativePath = QStringLiteral("/cvat-native/detector/Scripts/python.exe");
        const auto fallback = QStringLiteral("python");
#else
        const auto relativePath = QStringLiteral("/cvat-native/detector/bin/python");
        const auto fallback = QStringLiteral("python3");
#endif
        const auto dataDirectory = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
        const QFileInfo detectorPython(dataDirectory + relativePath);
        python = !dataDirectory.isEmpty() && detectorPython.isFile() && detectorPython.isExecutable()
            ? detectorPython.absoluteFilePath()
            : fallback;
    }
    timeout->start(300000);
    process->start(python, arguments);
}

void JobWorkspace::chooseAutoAnnotationClass()
{
    if (!annotationsLoaded_ || displayedFrame_ != requestedFrame_) {
        showToast(QStringLiteral("Wait for the frame and annotations to load"), true, 4000);
        return;
    }

    struct Option {
        QString name;
        QString mode;
        int digit;
    };
    const QList<Option> options{
        {QStringLiteral("Circle"), QStringLiteral("circles"), 5},
        {QStringLiteral("Dimension Line"), QStringLiteral("dimensions"), 0},
        {QStringLiteral("Rectangle"), QStringLiteral("rectangles"), 2},
        {QStringLiteral("Hexagon"), QStringLiteral("hexagon"), 3},
        {QStringLiteral("Triangle"), QStringLiteral("triangle"), 9},
        {QStringLiteral("Oval"), QStringLiteral("oval"), 1},
        {QStringLiteral("Type 1 Callout"), QStringLiteral("type1"), 0},
        {QStringLiteral("Type 2 Callout"), QStringLiteral("type2"), 0},
        {QStringLiteral("Text"), QStringLiteral("headings"), 4},
        {QStringLiteral("Room Label"), QStringLiteral("room-text"), 4},
        {QStringLiteral("Dimension Text"), QStringLiteral("dimension-text"), 0},
        {QStringLiteral("Door"), QStringLiteral("doors"), 0},
    };
    const auto supportsRectangles = [](const Label& entry) {
        return !entry.hasParent &&
            (entry.type == QStringLiteral("any") || entry.type == QStringLiteral("rectangle"));
    };
    const auto resolveLabel = [&](const Option& selected) -> const Label* {
        const bool circles = selected.mode == QStringLiteral("circles");
        const bool callout = selected.mode.startsWith(QStringLiteral("type"));
        const int digit = selected.digit;
        const QString className = digit ? QStringLiteral("tag%1").arg(digit)
            : callout ? selected.mode
            : selected.mode == QStringLiteral("doors") ? QStringLiteral("door")
            : selected.mode == QStringLiteral("dimension-text") ? QStringLiteral("dimensiontext")
                                                               : QStringLiteral("dimensionline");
        static const QRegularExpression separator(QStringLiteral("[\\s_-]+"));
        const auto matchLabel = [this, &supportsRectangles](const QString& className) {
            return std::find_if(labels_.cbegin(), labels_.cend(), [&](const Label& entry) {
                const QString name = QString(entry.name).remove(separator).toCaseFolded();
                return supportsRectangles(entry) && (name == className || name == className + QLatin1Char('s'));
            });
        };
        if (digit) {
            const auto* bound = model_->label(Settings::instance().altHotkeyLabel(digit));
            if (bound && supportsRectangles(*bound)) {
                return bound;
            }
        }
        auto namedLabel = matchLabel(className);
        if (callout && namedLabel == labels_.cend()) {
            const QRegularExpression pattern(QStringLiteral("^(?:tag|callout)?%1(?![0-9])").arg(className));
            namedLabel = std::find_if(labels_.cbegin(), labels_.cend(), [&](const Label& entry) {
                const QString name = QString(entry.name).remove(separator).toCaseFolded();
                return supportsRectangles(entry) && pattern.match(name).hasMatch();
            });
        }
        if (selected.mode == QStringLiteral("doors") && namedLabel == labels_.cend()) {
            namedLabel = matchLabel(QStringLiteral("tagdoor"));
        }
        if (selected.mode == QStringLiteral("dimension-text") && namedLabel == labels_.cend()) {
            namedLabel = matchLabel(QStringLiteral("dimtext"));
        }
        const Label* label = namedLabel != labels_.cend() ? &*namedLabel : nullptr;
        if (digit && !label) {
            const auto* bound = labelForNumberShortcut(digit, true);
            if (bound && supportsRectangles(*bound)) {
                label = bound;
            }
        }
        if (circles && !label) {
            auto fallback = matchLabel(QStringLiteral("circle"));
            if (fallback == labels_.cend()) {
                fallback = matchLabel(QStringLiteral("cricle"));
            }
            label = fallback != labels_.cend() ? &*fallback : nullptr;
        }
        return label;
    };

    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("Auto Annotate"));
    auto* layout = new QVBoxLayout(&dialog);
    auto* classLabel = new QLabel(QStringLiteral("Class"), &dialog);
    auto* classSelector = new QComboBox(&dialog);
    classLabel->setBuddy(classSelector);
    for (const auto& option : options) {
        classSelector->addItem(option.name);
    }
    const auto previous = std::find_if(options.cbegin(), options.cend(), [this](const Option& option) {
        return option.mode == autoAnnotationMode_ ||
            (option.mode == QStringLiteral("headings") && autoAnnotationMode_ == QStringLiteral("mep-text"));
    });
    if (previous != options.cend()) {
        classSelector->setCurrentIndex(int(previous - options.cbegin()));
    }
    auto* destination = new QLabel(&dialog);
    destination->setTextFormat(Qt::PlainText);
    auto* doorClass = new QComboBox(&dialog);
    auto* mepSheet = new QCheckBox(QStringLiteral("MEP sheet: detect equipment tags"), &dialog);
    mepSheet->setToolTip(QStringLiteral("Include headings above rectangles and standalone tags such as LG1 and PB-2. Skip text inside label rectangles."));
    mepSheet->setChecked(autoAnnotationMode_ == QStringLiteral("mep-text"));
    doorClass->setAccessibleName(QStringLiteral("Door label"));
    doorClass->addItem(QStringLiteral("Choose a Door label"));
    for (const auto& label : labels_) {
        if (supportsRectangles(label)) {
            doorClass->addItem(label.name, label.id);
        }
    }
    doorClass->setCurrentIndex(std::max(0, doorClass->findData(doorAnnotationLabel_)));
    const auto updateDestination = [&](int index) {
        const auto& selected = options.at(index);
        mepSheet->setVisible(selected.mode == QStringLiteral("headings"));
        const auto* label = resolveLabel(selected);
        const bool chooseDoorClass = selected.mode == QStringLiteral("doors") && !label;
        doorClass->setVisible(chooseDoorClass && doorClass->count() > 1);
        const auto binding = selected.digit
            ? QStringLiteral("Tag %1").arg(selected.digit) : selected.name;
        destination->setText(label
            ? QStringLiteral("%1 → %2").arg(binding, label->name)
            : chooseDoorClass && doorClass->count() > 1
                ? QStringLiteral("CVAT label for detected doors")
                : QStringLiteral("%1 · No compatible CVAT label").arg(binding));
    };
    connect(classSelector, &QComboBox::currentIndexChanged, &dialog, updateDestination);
    updateDestination(classSelector->currentIndex());
    auto* continuous = new QCheckBox(QStringLiteral("Keep drawing after detection"), &dialog);
    continuous->setChecked(continuousDetection_);
    bool openDoorDetector = false;
    auto* doorSuggestions = new QPushButton(QStringLiteral("Door detector suggestions…"), &dialog);
    doorSuggestions->setToolTip(QStringLiteral(
        "Review door detections from Roboflow cloud or a local CVAT Bridge detector server"));
    connect(doorSuggestions, &QPushButton::clicked, &dialog, [&]() {
        openDoorDetector = true;
        dialog.accept();
    });
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    buttons->button(QDialogButtonBox::Ok)->setText(QStringLiteral("Draw Region"));
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(classLabel);
    layout->addWidget(classSelector);
    layout->addWidget(mepSheet);
    layout->addWidget(continuous);
    layout->addWidget(destination);
    layout->addWidget(doorClass);
    layout->addWidget(doorSuggestions);
    layout->addWidget(buttons);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    if (openDoorDetector) {
        showDoorDetector();
        return;
    }

    const auto& selected = options.at(classSelector->currentIndex());
    const int digit = selected.digit;
    const auto* label = resolveLabel(selected);
    if (!label && selected.mode == QStringLiteral("doors")) {
        const auto* mapped = model_->label(doorClass->currentData().toInt());
        if (mapped && supportsRectangles(*mapped)) {
            label = mapped;
            doorAnnotationLabel_ = mapped->id;
        }
    }
    if (!label) {
        const auto message = digit
            ? QStringLiteral("Bind Tag %1 to a Rectangle or Any label in Bind keys").arg(digit)
            : QStringLiteral("This job needs a %1 label with type Rectangle or Any").arg(selected.name);
        showToast(message, true, 5000);
        return;
    }

    autoAnnotationMode_ = selected.mode == QStringLiteral("headings") && mepSheet->isChecked()
        ? QStringLiteral("mep-text") : selected.mode;
    continuousDetection_ = continuous->isChecked();
    autoAnnotationLabel_ = label->id;
    labelPanel_->setActiveLabel(label->id);
    canvas_->setActiveLabel(label->id);
    activateTool(CanvasTool::AutoAnnotate);
    canvas_->setFocus();
    const auto hint = autoAnnotationMode_ == QStringLiteral("mep-text")
        ? QStringLiteral("Draw around the MEP tags to detect (Esc to cancel)")
        : selected.mode == QStringLiteral("headings")
        ? QStringLiteral("Include the heading and the rectangle or floor area below it (Esc to cancel)")
        : selected.mode == QStringLiteral("dimension-text")
            ? QStringLiteral("Include the measurement and its dimension line (Esc to cancel)")
        : selected.mode == QStringLiteral("dimensions")
            ? QStringLiteral("Include both endpoint ticks of each dimension line (Esc to cancel)")
            : QStringLiteral("Include the full %1 outline in the selection (Esc to cancel)")
                  .arg(selected.name.toLower());
    setStatus(hint);
}

void JobWorkspace::showNewLabelDialog()
{
    if (labels_.isEmpty()) {
        setStatus(QStringLiteral("This job has no labels defined"), true);
        showToast(QStringLiteral("✕ No labels defined for this job"), true);
        return;
    }

    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("Draw New Label · Select Class (L)"));
    dialog.resize(380, 420);

    auto* layout = new QVBoxLayout(&dialog);
    layout->setSpacing(8);

    auto* header = new QLabel(QStringLiteral("<b>Choose a class to draw:</b>"), &dialog);
    layout->addWidget(header);

    auto* searchEdit = new QLineEdit(&dialog);
    searchEdit->setPlaceholderText(QStringLiteral("Search classes (type to filter)…"));
    searchEdit->setClearButtonEnabled(true);
    layout->addWidget(searchEdit);

    auto* listWidget = new QListWidget(&dialog);
    listWidget->setAlternatingRowColors(true);
    listWidget->setSpacing(2);

    const int activeId = labelPanel_->activeLabel();
    QListWidgetItem* activeItem = nullptr;

    for (int i = 0; i < labels_.size(); ++i) {
        const auto& label = labels_[i];
        QPixmap pixmap(14, 14);
        pixmap.fill(QColor(label.color.isEmpty() ? QStringLiteral("#888888") : label.color));

        QString itemText = label.name;
        if (i < 9) {
            itemText += QStringLiteral("  [%1]").arg(i + 1);
        }
        auto* item = new QListWidgetItem(QIcon(pixmap), itemText, listWidget);
        item->setData(Qt::UserRole, label.id);
        item->setData(Qt::UserRole + 1, label.name);
        item->setSizeHint(QSize(0, 28));

        if (label.id == activeId) {
            activeItem = item;
        }
    }

    if (activeItem) {
        listWidget->setCurrentItem(activeItem);
    } else if (listWidget->count() > 0) {
        listWidget->setCurrentRow(0);
    }

    layout->addWidget(listWidget, 1);

    auto* buttonBox = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    if (auto* okBtn = buttonBox->button(QDialogButtonBox::Ok)) {
        okBtn->setText(QStringLiteral("Draw Rectangle"));
    }
    layout->addWidget(buttonBox);

    auto selectFirstVisible = [listWidget]() {
        for (int i = 0; i < listWidget->count(); ++i) {
            auto* it = listWidget->item(i);
            if (!it->isHidden()) {
                listWidget->setCurrentItem(it);
                break;
            }
        }
    };

    connect(searchEdit, &QLineEdit::textChanged, &dialog, [listWidget, selectFirstVisible](const QString& text) {
        const QString trimmed = text.trimmed();
        for (int i = 0; i < listWidget->count(); ++i) {
            auto* item = listWidget->item(i);
            const QString name = item->data(Qt::UserRole + 1).toString();
            const bool match = trimmed.isEmpty() || name.contains(trimmed, Qt::CaseInsensitive);
            item->setHidden(!match);
        }
        selectFirstVisible();
    });

    auto* navFilter = new ArrowNavigationFilter(listWidget, &dialog);
    searchEdit->installEventFilter(navFilter);

    connect(searchEdit, &QLineEdit::returnPressed, &dialog, [&dialog]() {
        dialog.accept();
    });

    connect(listWidget, &QListWidget::itemDoubleClicked, &dialog, [&dialog](QListWidgetItem*) {
        dialog.accept();
    });
    connect(buttonBox, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttonBox, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

    searchEdit->setFocus();

    if (dialog.exec() == QDialog::Accepted) {
        auto* current = listWidget->currentItem();
        if (!current || current->isHidden()) {
            selectFirstVisible();
            current = listWidget->currentItem();
        }
        if (current && !current->isHidden()) {
            const int labelId = current->data(Qt::UserRole).toInt();
            const QString labelName = current->data(Qt::UserRole + 1).toString();
            labelPanel_->setActiveLabel(labelId);
            canvas_->setActiveLabel(labelId);
            activateTool(CanvasTool::Rectangle);

            const QString msg = QStringLiteral("Ready to draw '%1' — click opposite corners to create rectangle (Esc to cancel)")
                                    .arg(labelName);
            setStatus(msg);
            showToast(QStringLiteral("Drawing '%1'").arg(labelName), false, 2500);
        }
    }
}

void JobWorkspace::showLabelContextMenu(const QString& key, const QPoint& globalPos)
{
    if (!model_) {
        return;
    }
    const auto optVisible = model_->visibleShape(key);
    if (!optVisible) {
        return;
    }
    const auto visible = *optVisible;
    const int currentLabelId = visible.shape.labelId;
    const Label* currentLabel = model_->label(currentLabelId);
    const QString currentName = currentLabel ? currentLabel->name : QStringLiteral("id %1").arg(currentLabelId);

    QMenu menu(this);
    const int selectedCount = model_->selection().size();
    const QString headerText = selectedCount > 1
        ? QStringLiteral("Change Class of %1 selected (Current: %2)")
              .arg(selectedCount).arg(currentName)
        : QStringLiteral("Change Class (Current: %1)").arg(currentName);
    auto* headerAction = menu.addAction(headerText);
    headerAction->setEnabled(false);
    QFont hFont = headerAction->font();
    hFont.setBold(true);
    headerAction->setFont(hFont);

    // A search row inside the popup keeps long class lists usable. Typing
    // filters the class actions in place; Enter picks the first match.
    auto* searchAction = new QWidgetAction(&menu);
    auto* searchEdit = new QLineEdit(&menu);
    searchEdit->setPlaceholderText(QStringLiteral("Search classes…"));
    searchEdit->setClearButtonEnabled(true);
    searchEdit->setMinimumWidth(260);
    searchAction->setDefaultWidget(searchEdit);
    menu.addAction(searchAction);
    menu.addSeparator();

    QVector<QAction*> labelActions;
    for (const auto& label : labels_) {
        QPixmap pixmap(14, 14);
        pixmap.fill(QColor(label.color.isEmpty() ? QStringLiteral("#888888") : label.color));
        auto* action = menu.addAction(QIcon(pixmap), label.name);
        action->setData(label.name);
        action->setCheckable(true);
        if (label.id == currentLabelId) {
            action->setChecked(true);
        }
        labelActions.push_back(action);
        connect(action, &QAction::triggered, this, [this, label]() {
            changeSelectionLabel(label.id);
        });
    }

    auto* noMatch = menu.addAction(QStringLiteral("No matching classes"));
    noMatch->setEnabled(false);
    noMatch->setVisible(false);

    menu.addSeparator();
    auto* rotateCw = menu.addAction(makeIcon(Icon::Rotate),
                                    QStringLiteral("Rotate 15° clockwise"));
    connect(rotateCw, &QAction::triggered, this, [this]() { rotateSelection(15.0); });
    auto* rotateCcw = menu.addAction(makeIcon(Icon::Rotate),
                                     QStringLiteral("Rotate 15° counter-clockwise"));
    connect(rotateCcw, &QAction::triggered, this, [this]() { rotateSelection(-15.0); });

    connect(searchEdit, &QLineEdit::textChanged, &menu,
            [labelActions, noMatch](const QString& text) {
        const QString query = text.trimmed();
        bool anyVisible = false;
        for (auto* action : labelActions) {
            const bool match = query.isEmpty() ||
                               action->data().toString().contains(query, Qt::CaseInsensitive);
            action->setVisible(match);
            anyVisible = anyVisible || match;
        }
        noMatch->setVisible(!anyVisible);
    });
    connect(searchEdit, &QLineEdit::returnPressed, &menu, [&menu, labelActions]() {
        for (auto* action : labelActions) {
            if (action->isVisible()) {
                action->trigger();
                menu.close();
                return;
            }
        }
    });
    auto* cancelShortcut = new QShortcut(QKeySequence::Cancel, &menu);
    cancelShortcut->setContext(Qt::WidgetWithChildrenShortcut);
    connect(cancelShortcut, &QShortcut::activated, &menu, &QMenu::close);

    QTimer::singleShot(0, searchEdit, [searchEdit]() {
        searchEdit->setFocus(Qt::PopupFocusReason);
        searchEdit->selectAll();
    });
    menu.exec(globalPos);
}

void JobWorkspace::showGrowDialog(bool selectedOnly)
{
    if (!model_) {
        return;
    }

    auto& openDialog = selectedOnly ? growSelectedDialog_ : growDialog_;
    if (openDialog) {
        openDialog->raise();
        openDialog->activateWindow();
        return;
    }

    auto* dialog = new QDialog(this);
    openDialog = dialog;
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowFlags(Qt::Tool | Qt::WindowTitleHint | Qt::WindowCloseButtonHint | Qt::CustomizeWindowHint);
    if (!selectedOnly) {
        dialog->resize(460, 460);
    }

    auto* layout = new QVBoxLayout(dialog);
    layout->setSpacing(10);

    auto* header = new QLabel(dialog);
    layout->addWidget(header);

    const auto eligible = [this, selectedOnly](const AnnotationModel::VisibleShape& visible) {
        return visible.shape.type == QStringLiteral("rectangle") && visible.shape.points.size() == 4 &&
            (!selectedOnly || model_->selection().contains(visible.key));
    };
    auto countRectsForFrame = [this, eligible]() -> QHash<int, int> {
        QHash<int, int> counts;
        for (const auto& visible : model_->visibleShapes()) {
            if (eligible(visible)) {
                counts[visible.shape.labelId]++;
            }
        }
        return counts;
    };

    LabelFilterWidget* filter = nullptr;
    if (!selectedOnly) {
        filter = new LabelFilterWidget(labels_, countRectsForFrame(), QStringLiteral("rectangles"), dialog);
        layout->addWidget(filter, 1);
    }

    auto updateHeader = [this, header, filter, dialog, countRectsForFrame]() {
        const int frame = model_->currentFrame();
        if (filter) {
            dialog->setWindowTitle(QStringLiteral("Grow / shrink rectangles · Frame %1").arg(frame));
        }
        if (!filter) {
            dialog->setWindowTitle(QStringLiteral("Grow / shrink selected labels · Frame %1").arg(frame));
            int count = 0;
            const auto counts = countRectsForFrame();
            for (int matches : counts) {
                count += matches;
            }
            header->setText(count > 0 ? QStringLiteral("%1 selected rectangle(s)").arg(count)
                                      : QStringLiteral("Select rectangles on the canvas to resize them."));
        } else if (filter->hasMatchingLabels()) {
            header->setText(QStringLiteral("<b>Frame %1</b>: Select rectangle classes to grow or shrink in real time.")
                                .arg(frame));
        } else {
            header->setText(QStringLiteral("<b>Frame %1</b>: <span style=\"color:#e53e3e;\">No rectangle annotations on this frame.</span>")
                                .arg(frame));
        }
    };
    updateHeader();

    auto* form = new QFormLayout;
    auto* amount = new QDoubleSpinBox(dialog);
    amount->setRange(0.1, 2000.0);
    amount->setValue(5.0);
    amount->setSingleStep(1.0);
    amount->setSuffix(QStringLiteral(" px per side"));
    amount->setToolTip(QStringLiteral("Amount in pixels to expand (Grow) or contract (Shrink) rectangle boundaries"));
    form->addRow(QStringLiteral("Amount:"), amount);
    layout->addLayout(form);

    auto* actionLayout = new QHBoxLayout;
    actionLayout->setSpacing(8);

    auto* growBtn = new QPushButton(QStringLiteral("Grow (+)"), dialog);
    growBtn->setStyleSheet(QStringLiteral("font-weight: 600; padding: 6px 14px;"));
    auto* shrinkBtn = new QPushButton(QStringLiteral("Shrink (−)"), dialog);
    shrinkBtn->setStyleSheet(QStringLiteral("font-weight: 600; padding: 6px 14px;"));
    auto* undoBtn = new QPushButton(QStringLiteral("Undo"), dialog);
    undoBtn->setEnabled(model_->canUndo());
    auto* closeBtn = new QPushButton(QStringLiteral("Close"), dialog);

    const bool hasRects = !countRectsForFrame().isEmpty();
    growBtn->setEnabled(hasRects);
    shrinkBtn->setEnabled(hasRects);

    actionLayout->addWidget(growBtn);
    actionLayout->addWidget(shrinkBtn);
    actionLayout->addWidget(undoBtn);
    actionLayout->addStretch(1);
    actionLayout->addWidget(closeBtn);
    layout->addLayout(actionLayout);

    connect(closeBtn, &QPushButton::clicked, dialog, &QDialog::close);

    auto apply = [this, filter, amount, undoBtn, eligible](double direction) -> bool {
        const QSet<int> selectedLabels = filter ? filter->selectedLabelIds() : QSet<int>{};
        if (filter && selectedLabels.isEmpty()) {
            QMessageBox::warning(this, QStringLiteral("No labels selected"),
                                 QStringLiteral("Check at least one label to grow or shrink."));
            return false;
        }

        const double step = amount->value();
        const double delta = direction * step;
        QVector<QPair<QString, Shape>> updates;

        for (const auto& visible : model_->visibleShapes()) {
            if (!eligible(visible) || (filter && !selectedLabels.contains(visible.shape.labelId))) {
                continue;
            }
            Shape shape = visible.shape;
            const double x1 = std::min(shape.points[0], shape.points[2]);
            const double x2 = std::max(shape.points[0], shape.points[2]);
            const double y1 = std::min(shape.points[1], shape.points[3]);
            const double y2 = std::max(shape.points[1], shape.points[3]);
            if (x2 - x1 + 2 * delta <= 0 || y2 - y1 + 2 * delta <= 0) {
                continue;
            }
            shape.points = {x1 - delta, y1 - delta, x2 + delta, y2 + delta};
            updates.push_back({visible.key, shape});
        }

        if (updates.isEmpty()) {
            showToast(QStringLiteral("No rectangles could be resized"), true);
            return false;
        }

        const int changed = model_->updateVisibleShapes(updates);
        if (changed > 0) {
            canvas_->scene()->update();
            canvas_->viewport()->update();
            QCoreApplication::processEvents();

            const QString actionWord = direction > 0 ? QStringLiteral("Grown") : QStringLiteral("Shrunk");
            const QString msg = QStringLiteral("%1 %2 rectangle(s) by %3 px on frame %4; save to sync")
                                    .arg(actionWord).arg(changed).arg(step, 0, 'f', 1).arg(model_->currentFrame());
            setStatus(msg);
            showToast(QStringLiteral("✓ ") + msg, false, 2500);
            undoBtn->setEnabled(model_->canUndo());
            return true;
        }
        return false;
    };

    connect(growBtn, &QPushButton::clicked, dialog, [apply]() { apply(1.0); });
    connect(shrinkBtn, &QPushButton::clicked, dialog, [apply]() { apply(-1.0); });

    connect(undoBtn, &QPushButton::clicked, dialog, [this, undoBtn]() {
        if (model_->undo()) {
            canvas_->scene()->update();
            canvas_->viewport()->update();
            QCoreApplication::processEvents();
            undoBtn->setEnabled(model_->canUndo());
            showToast(QStringLiteral("Undone last action"), false, 2000);
        }
    });

    connect(model_, &AnnotationModel::undoStackChanged, dialog, [this, undoBtn]() {
        undoBtn->setEnabled(model_->canUndo());
    });

    const auto refresh = [this, filter, updateHeader, countRectsForFrame, growBtn, shrinkBtn]() {
        const auto counts = countRectsForFrame();
        if (filter) {
            filter->reload(labels_, counts, QStringLiteral("rectangles"));
        }
        updateHeader();
        growBtn->setEnabled(!counts.isEmpty());
        shrinkBtn->setEnabled(!counts.isEmpty());
    };
    connect(model_, &AnnotationModel::frameChanged, dialog, refresh);
    if (selectedOnly) {
        connect(model_, &AnnotationModel::selectionChanged, dialog, refresh);
    }

    dialog->show();
}

void JobWorkspace::showMoveDialog()
{
    if (!model_) {
        return;
    }
    const int frame = model_->currentFrame();

    // Count all visible annotations per label strictly on the current frame
    QHash<int, int> shapeCounts;
    for (const auto& visible : model_->visibleShapes()) {
        shapeCounts[visible.shape.labelId]++;
    }

    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("Move annotations · Frame %1").arg(frame));
    dialog.resize(460, 440);

    auto* layout = new QVBoxLayout(&dialog);
    layout->setSpacing(10);

    auto* header = new QLabel(
        QStringLiteral("<b>Frame %1</b>: Select classes to shift in position.").arg(frame), &dialog);
    layout->addWidget(header);

    auto* filter = new LabelFilterWidget(labels_, shapeCounts, QStringLiteral("items"), &dialog);
    layout->addWidget(filter, 1);

    auto* form = new QFormLayout;
    auto* dx = new QDoubleSpinBox(&dialog);
    auto* dy = new QDoubleSpinBox(&dialog);
    dx->setRange(-100000, 100000);
    dy->setRange(-100000, 100000);
    dx->setValue(0.0);
    dy->setValue(0.0);
    dx->setSuffix(QStringLiteral(" px"));
    dy->setSuffix(QStringLiteral(" px"));
    form->addRow(QStringLiteral("X offset"), dx);
    form->addRow(QStringLiteral("Y offset"), dy);
    layout->addLayout(form);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    if (!filter->hasMatchingLabels()) {
        if (auto* okBtn = buttons->button(QDialogButtonBox::Ok)) {
            okBtn->setEnabled(false);
        }
    }
    layout->addWidget(buttons);

    connect(buttons, &QDialogButtonBox::accepted, &dialog, [&]() {
        const QSet<int> selectedLabels = filter->selectedLabelIds();
        if (selectedLabels.isEmpty()) {
            QMessageBox::warning(this, QStringLiteral("No labels selected"),
                                 QStringLiteral("Check at least one label to move."));
            return;
        }
        if (dx->value() == 0.0 && dy->value() == 0.0) {
            dialog.accept();
            return;
        }
        QVector<QPair<QString, Shape>> updates;
        for (const auto& visible : model_->visibleShapes()) {
            if (!selectedLabels.contains(visible.shape.labelId)) {
                continue;
            }
            Shape shape = visible.shape;
            Geometry::translate(shape.points, dx->value(), dy->value());
            updates.push_back({visible.key, shape});
        }
        const int changed = model_->updateVisibleShapes(updates);
        canvas_->scene()->update();
        canvas_->viewport()->update();
        QCoreApplication::processEvents();

        const QString msg = QStringLiteral("Moved %1 annotation(s) on frame %2; save to sync")
                                .arg(changed).arg(frame);
        setStatus(msg);
        showToast(QStringLiteral("✓ ") + msg, false, 3000);
        dialog.accept();
    });
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    dialog.exec();
}

void JobWorkspace::showRelabelDialog(bool selectedOnly)
{
    if (!model_) {
        return;
    }
    const int frame = model_->currentFrame();
    const auto selection = model_->selection();
    const bool hasSelection = !selection.isEmpty();

    if (selectedOnly && !hasSelection) {
        setStatus(QStringLiteral("Select labels first with Ctrl+click or Multi-label drag, then change their class"), true);
        showToast(QStringLiteral("Select labels first"), true, 2500);
        return;
    }

    QHash<int, int> shapeCounts;
    for (const auto& visible : model_->visibleShapes()) {
        shapeCounts[visible.shape.labelId]++;
    }

    QDialog dialog(this);
    dialog.setWindowTitle(selectedOnly
        ? QStringLiteral("Change class of selected labels · Frame %1").arg(frame)
        : QStringLiteral("Relabel annotations · Frame %1").arg(frame));
    dialog.resize(480, 280);

    auto* layout = new QVBoxLayout(&dialog);
    layout->setSpacing(10);

    auto* header = new QLabel(&dialog);
    header->setWordWrap(true);
    layout->addWidget(header);

    QCheckBox* onlySelectionBox = nullptr;
    if (hasSelection) {
        onlySelectionBox = new QCheckBox(
            QStringLiteral("Only change the currently selected annotation(s)"), &dialog);
        onlySelectionBox->setChecked(selectedOnly || hasSelection);
        layout->addWidget(onlySelectionBox);
    }

    auto* form = new QFormLayout;
    auto* fromLabel = new QLabel(QStringLiteral("Replace"), &dialog);
    auto* from = new QComboBox(&dialog);
    auto* to = new QComboBox(&dialog);
    for (const auto& label : labels_) {
        const int count = shapeCounts.value(label.id, 0);
        if (count > 0) {
            from->addItem(QStringLiteral("%1 (%2 on frame)").arg(label.name).arg(count), label.id);
        }
        to->addItem(label.name, label.id);
    }
    form->addRow(fromLabel, from);
    form->addRow(QStringLiteral("With"), to);
    layout->addLayout(form);

    auto* hint = new QLabel(
        QStringLiteral("Only the class changes — position, size, attributes, occlusion and rotation are preserved."),
        &dialog);
    hint->setStyleSheet(QStringLiteral("color: #888;"));
    hint->setWordWrap(true);
    layout->addWidget(hint);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    auto* okButton = buttons->button(QDialogButtonBox::Ok);
    layout->addWidget(buttons);

    auto refreshUi = [&]() {
        const bool only = onlySelectionBox && onlySelectionBox->isChecked();
        fromLabel->setEnabled(!only);
        from->setEnabled(!only);
        const bool usable = only ? hasSelection : from->count() > 0;
        if (okButton) {
            okButton->setEnabled(usable);
        }
        if (only) {
            header->setText(QStringLiteral("<b>Frame %1</b>: Change the class of <b>%2 selected annotation(s)</b>.")
                                .arg(frame).arg(selection.size()));
        } else if (!usable) {
            header->setText(QStringLiteral("<b>Frame %1</b>: <span style=\"color:#e53e3e;\">No annotations on this frame to relabel.</span>")
                                .arg(frame));
        } else {
            header->setText(QStringLiteral("<b>Frame %1</b>: Replace a class with another on this frame.").arg(frame));
        }
    };
    if (onlySelectionBox) {
        connect(onlySelectionBox, &QCheckBox::toggled, &dialog, refreshUi);
    }
    refreshUi();

    connect(buttons, &QDialogButtonBox::accepted, &dialog, [&]() {
        const bool only = onlySelectionBox && onlySelectionBox->isChecked();
        const int target = to->currentData().toInt();
        const Label* targetLabel = model_->label(target);
        const QString targetName = targetLabel ? targetLabel->name
                                               : QStringLiteral("id %1").arg(target);
        int changed = 0;
        if (only) {
            changed = model_->setObjectLabels(selection, target);
        } else {
            const int source = from->currentData().toInt();
            if (source == target) {
                dialog.accept();
                return;
            }
            // Collect first and relabel in one model mutation. Calling
            // setObjectLabel per object rebuilt the whole canvas and object
            // list once per annotation and made large frames appear to freeze.
            QSet<QString> keys;
            for (const auto& visible : model_->visibleShapes()) {
                if (visible.shape.labelId == source) {
                    keys.insert(visible.key);
                }
            }
            changed = model_->setObjectLabels(keys, target);
        }
        if (changed == 0) {
            setStatus(QStringLiteral("No classes were changed"));
            dialog.accept();
            return;
        }
        const QString msg = only
            ? QStringLiteral("Changed class of %1 selected annotation(s) to '%2'; save to sync")
                  .arg(changed).arg(targetName)
            : QStringLiteral("Relabeled %1 annotation(s) on frame %2; save to sync")
                  .arg(changed).arg(frame);
        setStatus(msg);
        showToast(QStringLiteral("✓ ") + msg, false, 3000);
        dialog.accept();
    });
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    dialog.exec();
}

void JobWorkspace::showDeleteDialog()
{
    if (!model_) {
        return;
    }
    const int frame = model_->currentFrame();

    QHash<int, int> shapeCounts;
    for (const auto& visible : model_->visibleShapes()) {
        shapeCounts[visible.shape.labelId]++;
    }
    for (const auto& tag : model_->visibleTags()) {
        shapeCounts[tag.labelId]++;
    }

    const bool hasSelection = !model_->selection().isEmpty();

    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("Delete annotations · Frame %1").arg(frame));
    dialog.resize(460, 440);

    auto* layout = new QVBoxLayout(&dialog);
    layout->setSpacing(10);

    auto* header = new QLabel(
        QStringLiteral("<b>Frame %1</b>: Select classes to delete from this frame.").arg(frame), &dialog);
    layout->addWidget(header);

    auto* filter = new LabelFilterWidget(labels_, shapeCounts, QStringLiteral("items"), &dialog);
    layout->addWidget(filter, 1);

    QCheckBox* onlySelectionBox = nullptr;
    if (hasSelection) {
        onlySelectionBox = new QCheckBox(
            QStringLiteral("Only delete currently selected annotation(s) of the checked classes"), &dialog);
        layout->addWidget(onlySelectionBox);
    }

    auto* buttons = new QDialogButtonBox(&dialog);
    auto* deleteBtn = buttons->addButton(QStringLiteral("Delete"), QDialogButtonBox::DestructiveRole);
    if (!filter->hasMatchingLabels()) {
        deleteBtn->setEnabled(false);
    }
    buttons->addButton(QDialogButtonBox::Cancel);
    layout->addWidget(buttons);

    connect(deleteBtn, &QPushButton::clicked, &dialog, [&]() {
        const QSet<int> selectedLabels = filter->selectedLabelIds();
        if (selectedLabels.isEmpty()) {
            QMessageBox::warning(this, QStringLiteral("No labels selected"),
                                 QStringLiteral("Check at least one label to delete."));
            return;
        }
        const bool onlySelected = onlySelectionBox && onlySelectionBox->isChecked();
        const auto activeSelection = model_->selection();

        QSet<QString> keysToDelete;
        for (const auto& visible : model_->visibleShapes()) {
            if (!selectedLabels.contains(visible.shape.labelId)) {
                continue;
            }
            if (onlySelected && !activeSelection.contains(visible.key)) {
                continue;
            }
            keysToDelete.insert(visible.key);
        }
        for (const auto& tag : model_->visibleTags()) {
            if (!selectedLabels.contains(tag.labelId)) {
                continue;
            }
            const QString tagKey = model_->keyForTag(tag);
            if (onlySelected && !activeSelection.contains(tagKey)) {
                continue;
            }
            keysToDelete.insert(tagKey);
        }

        if (keysToDelete.isEmpty()) {
            QMessageBox::information(this, QStringLiteral("Nothing to delete"),
                                     QStringLiteral("No matching annotations found to delete on frame %1.").arg(frame));
            return;
        }

        const int count = keysToDelete.size();
        model_->removeObjects(keysToDelete);
        canvas_->scene()->update();
        canvas_->viewport()->update();
        QCoreApplication::processEvents();

        const QString msg = QStringLiteral("Deleted %1 annotation(s) on frame %2; save to sync")
                                .arg(count).arg(frame);
        setStatus(msg);
        showToast(msg, false, 3000);
        dialog.accept();
    });
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    dialog.exec();
}

void JobWorkspace::updateActions()
{
    if (!saveAction_) {
        return;
    }
    const bool hasSelection = model_ && !model_->selection().isEmpty();
    saveAction_->setEnabled(annotationsLoaded_ && !saving_);
    undoAction_->setEnabled(!saving_ && model_->canUndo());
    redoAction_->setEnabled(!saving_ && model_->canRedo());
    deleteAction_->setEnabled(!saving_ && hasSelection);
    if (rotateAction_) {
        rotateAction_->setEnabled(!saving_ && hasSelection);
    }
    if (relabelSelectionAction_) {
        relabelSelectionAction_->setEnabled(!saving_ && annotationsLoaded_ && hasSelection);
    }
}

void JobWorkspace::ensureVisibleActiveLabel()
{
    if (!model_ || !labelPanel_ || !canvas_ ||
        !model_->isLabelHidden(canvas_->activeLabel())) {
        return;
    }
    for (const Label& label : labels_) {
        if (!model_->isLabelHidden(label.id)) {
            labelPanel_->setActiveLabel(label.id);
            canvas_->setActiveLabel(label.id);
            return;
        }
    }
}

void JobWorkspace::updateTitle()
{
    if (!titleLabel_) {
        return;
    }
    QString title = job_.taskName.isEmpty()
        ? QStringLiteral("Job %1").arg(job_.id)
        : QStringLiteral("%1 · job %2").arg(job_.taskName).arg(job_.id);
    if (!job_.projectName.isEmpty()) {
        title += QStringLiteral(" · %1").arg(job_.projectName);
    }
    titleLabel_->setToolTip(title);
    const QFontMetrics metrics(titleLabel_->font());
    titleLabel_->setText(metrics.elidedText(
        title, Qt::ElideRight, std::max(40, titleLabel_->maximumWidth() - 24)));
    const bool dirty = model_ && model_->isDirty();
    if (dirty) {
        dirtyLabel_->setText(QStringLiteral("● Saved locally · use Save to sync to server"));
        dirtyLabel_->setStyleSheet(QStringLiteral(
            "color: #eab308; font-weight: 600; padding: 2px 8px; "
            "border-radius: 4px; background: rgba(234, 179, 8, 0.15);"));
    } else if (annotationsLoaded_) {
        dirtyLabel_->setText(QStringLiteral("✓ Saved to server"));
        dirtyLabel_->setStyleSheet(QStringLiteral(
            "color: #22c55e; font-weight: 600; padding: 2px 8px; "
            "border-radius: 4px; background: rgba(34, 197, 94, 0.15);"));
    } else {
        dirtyLabel_->setText(QString());
    }
}

void JobWorkspace::setStatus(const QString& message, bool error)
{
    statusLabel_->setStyleSheet(error ? QStringLiteral("color: #c44;")
                                      : QStringLiteral("color: #888;"));
    statusLabel_->setText(message);
}

void JobWorkspace::showToast(const QString& message, bool isError, int durationMs)
{
    if (!toast_) {
        toast_ = new ToastWidget(this);
    }
    toast_->showToast(message, isError, durationMs);
}

bool JobWorkspace::eventFilter(QObject* watched, QEvent* event)
{
    if (canvas_ && (watched == canvas_ || watched == canvas_->viewport()) &&
        event->type() == QEvent::KeyPress && canvas_->tool() == CanvasTool::Select &&
        !canvas_->isPlacingTemplate()) {
        const auto* key = static_cast<QKeyEvent*>(event);
        const bool browse = key->key() == Qt::Key_Up || key->key() == Qt::Key_Down;
        const auto* current = objectList_->currentItem();
        if (browse && key->modifiers() == Qt::NoModifier && current &&
            model_->selection().contains(current->data(Qt::UserRole).toString())) {
            sidebarToggle_->setChecked(true);
            const int direction = key->key() == Qt::Key_Up ? -1 : 1;
            const int row = std::clamp(objectList_->currentRow() + direction, 0, objectList_->count() - 1);
            objectList_->setFocus(Qt::OtherFocusReason);
            objectList_->setCurrentRow(row);
            objectList_->scrollToItem(objectList_->currentItem());
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}

void JobWorkspace::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    if (toast_ && toast_->isVisible()) {
        const int x = (width() - toast_->width()) / 2;
        toast_->move(x, 46);
    }
}

void JobWorkspace::setTool(int tool)
{
    activateTool(static_cast<CanvasTool>(tool));
}

void JobWorkspace::activateTool(CanvasTool tool)
{
    if (tool != CanvasTool::AutoAnnotate) {
        resumeDetection_ = false;
    }
    if (!canvas_) {
        return;
    }
    if (toolGroup_) {
        const auto displayedTool = tool == CanvasTool::AutoAnnotate ? CanvasTool::Select : tool;
        for (QAction* action : toolGroup_->actions()) {
            if (action->data().toInt() == static_cast<int>(displayedTool)) {
                const QSignalBlocker blocker(action);
                action->setChecked(true);
                refreshIcon(action);
                break;
            }
        }
    }
    canvas_->setTool(tool);
}

void JobWorkspace::saveRemote(std::function<void(bool)> done, bool silent)
{
    if (saving_) {
        if (done) {
            done(false);
        }
        return;
    }
    if (!annotationsLoaded_) {
        setStatus(QStringLiteral("Cannot save: annotations still loading from server"), true);
        if (!silent) {
            showToast(QStringLiteral("✕ Still loading annotations — try again in a moment"), true, 4000);
        }
        if (done) {
            done(false);
        }
        return;
    }

    const auto patch = model_->buildPatch();
    if (!patch.any()) {
        model_->markClean();
        dirtyLabel_->setText(QStringLiteral("✓ Saved to server"));
        dirtyLabel_->setStyleSheet(QStringLiteral(
            "color: #22c55e; font-weight: 600; padding: 2px 8px; "
            "border-radius: 4px; background: rgba(34, 197, 94, 0.15);"));
        if (!silent) {
            setStatus(QStringLiteral("Server up to date · No unsaved changes"));
            showToast(QStringLiteral("✓ Server up to date · No unsaved changes"), false, 3000);
        }
        if (done) {
            done(true);
        }
        return;
    }

    saving_ = true;
    updateActions();
    // Do not start a full local snapshot here: queuing the recovery patches
    // below writes to the same SQLite database, and a large snapshot running
    // in the background would make the UI thread wait on the write lock.
    if (snapshotTimer_) {
        snapshotTimer_->stop();
    }
    if (recovery_) {
        recovery_->clearJob(job_.id);
    }
    if (!silent) {
        showToast(QStringLiteral("⏳ Saving changes to server…"), false, 10000);
        setStatus(QStringLiteral("Saving changes to server…"));
    }

    struct Operation {
        PatchAction action;
        LabeledData data;
        qint64 pendingId = -1;
    };
    auto operations = std::make_shared<QVector<Operation>>();
    auto addOperation = [this, operations](PatchAction action, const LabeledData& data) {
        Operation operation;
        operation.action = action;
        operation.data = data;
        if (recovery_) {
            operation.pendingId = recovery_->queuePatch(
                job_.id, model_->currentFrame(), AnnotationsApi::actionName(action), data);
        }
        operations->push_back(operation);
    };
    if (patch.hasRemove()) {
        addOperation(PatchAction::Delete, patch.remove);
    }
    if (patch.hasUpdate()) {
        addOperation(PatchAction::Update, patch.update);
    }
    if (patch.hasCreate()) {
        addOperation(PatchAction::Create, patch.create);
    }

    const QPointer<JobWorkspace> self(this);
    auto finish = [self, operations, done, silent](bool ok, const QString& error) {
        if (!self) {
            if (done) {
                done(ok);
            }
            return;
        }
        if (!ok) {
            self->saving_ = false;
            self->setStatus(QStringLiteral("Save failed: ") + error, true);
            if (!silent) {
                self->showToast(QStringLiteral("✕ Save failed: ") + error, true, 5000);
            }
            self->updateActions();
            if (done) {
                done(false);
            }
            return;
        }

        // All PATCH operations succeeded — mark clean immediately so the UI
        // reflects the saved state without waiting for a second round-trip.
        for (const auto& operation : *operations) {
            if (self->recovery_ && operation.pendingId > 0) {
                self->recovery_->removePatch(operation.pendingId);
            }
        }
        self->model_->markClean();
        self->annotationsLoaded_ = true;
        self->saving_ = false;
        if (self->recovery_) {
            self->recovery_->clearJob(self->job_.id);
        }
        if (self->store_) {
            self->store_->removeSnapshot(self->job_.id, -1);
        }
        if (!silent) {
            self->setStatus(QStringLiteral("Saved changes to server"));
            self->showToast(QStringLiteral("✓ Saved changes to server"), false, 3000);
        }
        self->dirtyLabel_->setText(QStringLiteral("✓ Saved to server"));
        self->dirtyLabel_->setStyleSheet(QStringLiteral(
            "color: #22c55e; font-weight: 600; padding: 2px 8px; "
            "border-radius: 4px; background: rgba(34, 197, 94, 0.15);"));
        self->updateActions();
        self->updateTitle();
        if (done) {
            done(true);
        }

        // Only a create needs the server round-trip: newly created objects get
        // real ids from the server. Updates and deletes keep their ids, so
        // reloading the whole job there would just stall large jobs for nothing.
        const bool hasCreates = std::any_of(
            operations->cbegin(), operations->cend(),
            [](const Operation& operation) { return operation.action == PatchAction::Create; });
        if (hasCreates) {
            // If this fails we stay in the already-clean state — no error shown.
            self->annotations_->get(self->job_.id, [self](Result<LabeledData> reloaded) {
                if (!self || !reloaded || !self->model_) {
                    return;
                }
                if (self->model_->isDirty()) {
                    return;
                }
                const int frame = self->model_->currentFrame();
                self->model_->load(*reloaded, frame);
                self->model_->markClean();
                self->refreshObjects();
            });
        }
    };

    struct SaveRunner {
        std::function<void(int)> run;
    };
    auto runner = std::make_shared<SaveRunner>();
    runner->run = [self, operations, runner, finish](int index) {
        if (!self) {
            runner->run = nullptr;
            return;
        }
        if (index >= operations->size()) {
            auto finishCb = finish;
            runner->run = nullptr;
            finishCb(true, {});
            return;
        }
        const Operation operation = (*operations)[index];
        self->annotations_->patch(self->job_.id, operation.action, operation.data,
                                  [self, runner, index, finish](Result<ApiResponse> result) {
            if (!result) {
                auto finishCb = finish;
                if (runner) {
                    runner->run = nullptr;
                }
                finishCb(false, result.error().toString());
                return;
            }
            if (self && runner && runner->run) {
                runner->run(index + 1);
            }
        });
    };
    runner->run(0);
}

void JobWorkspace::saveLocalSnapshot()
{
    if (!store_ || !store_->isOpen() || !model_) {
        return;
    }
    // A clean model already matches the server; writing the whole annotation
    // document again would only create needless database load.
    if (!model_->isDirty()) {
        return;
    }
    // Defer snapshot writes while a server save owns the database connection;
    // otherwise the two writers contend and freeze the UI on the lock.
    if (saving_) {
        if (snapshotTimer_) {
            snapshotTimer_->start();
        }
        return;
    }
    if (snapshotBusy_) {
        snapshotPending_ = true;
        return;
    }
    const quint64 revision = model_->revision();
    if (revision == lastSavedRevision_) {
        return;
    }

    const QString databasePath = store_->databasePath();
    const int jobId = job_.id;
    const LabeledData snapshot = model_->data();
    snapshotBusy_ = true;

    auto* watcher = new QFutureWatcher<bool>(this);
    connect(watcher, &QFutureWatcher<bool>::finished, this, [this, watcher, revision]() {
        if (watcher->result()) {
            lastSavedRevision_ = revision;
        }
        snapshotBusy_ = false;
        watcher->deleteLater();
        if (snapshotPending_ || (model_ && model_->revision() != lastSavedRevision_)) {
            snapshotPending_ = false;
            saveLocalSnapshot();
        }
    });
    watcher->setFuture(QtConcurrent::run([databasePath, jobId, snapshot]() {
        LocalStore workerStore;
        if (!workerStore.open(databasePath)) {
            return false;
        }
        RecoveryStore workerRecovery(&workerStore);
        const bool saved = workerRecovery.saveSnapshot(jobId, -1, snapshot);
        workerStore.close();
        return saved;
    }));
}

bool JobWorkspace::isDirty() const
{
    return model_ && model_->isDirty();
}

void JobWorkspace::requestBack()
{
    if (!model_ || !model_->isDirty()) {
        emit backRequested();
        return;
    }
    const auto answer = QMessageBox::question(
        this, QStringLiteral("Unsaved changes"),
        QStringLiteral("Save the changes to the server before leaving?"),
        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel,
        QMessageBox::Save);
    if (answer == QMessageBox::Cancel) {
        return;
    }
    if (answer == QMessageBox::Discard) {
        emit backRequested();
        return;
    }
    saveRemote([this](bool ok) {
        if (ok) {
            emit backRequested();
        }
    });
}

void JobWorkspace::deleteSelection()
{
    if (!model_ || model_->selection().isEmpty()) {
        return;
    }
    model_->removeObjects(model_->selection());
}

void JobWorkspace::rotateSelection(double degrees)
{
    if (!model_ || model_->selection().isEmpty()) {
        setStatus(QStringLiteral("Select a label to rotate"), true);
        return;
    }
    const auto selection = model_->selection();
    QVector<QPair<QString, Shape>> updates;
    for (const auto& visible : model_->visibleShapes()) {
        if (!selection.contains(visible.key)) {
            continue;
        }
        const QString& type = visible.shape.type;
        // Rotation belongs to bounding-box shapes. Free-form polygons and
        // points keep their geometry untouched.
        if (type != QStringLiteral("rectangle") && type != QStringLiteral("ellipse") &&
            type != QStringLiteral("cuboid") && type != QStringLiteral("mask")) {
            continue;
        }
        Shape shape = visible.shape;
        shape.rotation = normalizeRotation(shape.rotation + degrees);
        updates.append({visible.key, shape});
    }
    if (updates.isEmpty()) {
        setStatus(QStringLiteral("Only rectangles, ellipses and masks can be rotated"), true);
        return;
    }
    const int changed = model_->updateVisibleShapes(updates);
    if (changed == 0) {
        return;
    }
    const QString msg = changed == 1
        ? QStringLiteral("Rotated label to %1°; save to sync")
              .arg(QString::number(updates.first().second.rotation))
        : QStringLiteral("Rotated %1 labels by %2°; save to sync")
              .arg(changed).arg(QString::number(degrees));
    setStatus(msg);
    showToast(QStringLiteral("✓ ") + msg, false, 2200);
}

int JobWorkspace::changeSelectionLabel(int labelId)
{
    if (!model_ || model_->selection().isEmpty()) {
        return 0;
    }
    const int changed = model_->setObjectLabels(model_->selection(), labelId);
    if (changed == 0) {
        return 0;
    }

    canvas_->scene()->update();
    canvas_->viewport()->update();
    QCoreApplication::processEvents();

    const Label* label = model_->label(labelId);
    const QString name = label ? label->name : QStringLiteral("id %1").arg(labelId);
    const QString msg = changed == 1
        ? QStringLiteral("Changed class to '%1'; save to sync").arg(name)
        : QStringLiteral("Changed class of %1 selected annotations to '%2'; save to sync")
              .arg(changed).arg(name);
    setStatus(msg);
    showToast(QStringLiteral("✓ ") + msg, false, 2500);
    return changed;
}

void JobWorkspace::changeAttributes(const QVector<AttributeValue>& attributes)
{
    const QString key = selectedKey();
    if (!key.isEmpty()) {
        model_->setObjectAttributes(key, attributes);
    }
}

void JobWorkspace::changeOccluded(bool occluded)
{
    const QString key = selectedKey();
    if (!key.isEmpty()) {
        model_->setObjectOccluded(key, occluded);
    }
}

void JobWorkspace::applySettings()
{
    const auto& settings = Settings::instance();
    applyActionShortcuts();
    if (canvas_) {
        canvas_->setGuideColor(QColor(settings.guideColor()));
    }
    if (autosaveTimer_) {
        autosaveTimer_->setInterval(std::max(5, settings.autosaveSeconds()) * 1000);
    }
    if (autoDrawBox_ && autoDrawDelaySpin_ && autoPasteBox_ && autoPasteDelaySpin_) {
        const QSignalBlocker drawBlock(autoDrawBox_);
        const QSignalBlocker drawDelayBlock(autoDrawDelaySpin_);
        const QSignalBlocker pasteBlock(autoPasteBox_);
        const QSignalBlocker pasteDelayBlock(autoPasteDelaySpin_);
        autoDrawBox_->setChecked(settings.autoDrawAfterCreate());
        autoDrawDelaySpin_->setValue(settings.autoDrawDelayMs());
        autoPasteBox_->setChecked(settings.autoPasteAfterCreate());
        autoPasteDelaySpin_->setValue(settings.autoPasteDelayMs());
        autoDrawDelaySpin_->setEnabled(autoDrawBox_->isChecked());
        autoPasteDelaySpin_->setEnabled(autoPasteBox_->isChecked());
    }
}

} // namespace cvat
