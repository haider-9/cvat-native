#pragma once

#include "cvatnative/api/Models.h"
#include "cvatnative/model/Annotation.h"
#include "cvatnative/ui/AnnotationCanvas.h"

#include <QWidget>
#include <QPointer>

#include <functional>
#include <QList>

class QAction;
class QActionGroup;
class QCheckBox;
class QDialog;
class QLabel;
class QListWidget;
class QProcess;
class QResizeEvent;
class QSpinBox;
class QSplitter;
class QTimer;
class QToolBar;
class QToolButton;

namespace cvat {

class AnnotationsApi;
class AnnotationCanvas;
class AnnotationModel;
class JobsApi;
class LabelsApi;
class LabelPanel;
class LocalStore;
class MediaApi;
class MediaService;
class RecoveryStore;
class RequestHandle;
class ServerApi;
class ToastWidget;
class DoorDetectorDialog;

class JobWorkspace : public QWidget {
    Q_OBJECT
public:
    JobWorkspace(const Job& job, AnnotationsApi* annotations, JobsApi* jobs,
                 LabelsApi* labels, MediaService* media,
                 RecoveryStore* recovery, LocalStore* store,
                 QWidget* parent = nullptr);
    ~JobWorkspace() override;

    void applySettings();
    void addFullscreenControl(QAction* action);
    // Opens the quick guide that explains the workspace, toolbar and shortcuts.
    void showGuide();

    // Asks the user about unsaved work before emitting backRequested().
    void requestBack();
    [[nodiscard]] bool isDirty() const;

signals:
    void backRequested();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    void setupUi();
    void connectModel();
    void load();
    void refreshJob();
    void showActionShortcuts();
    void applyActionShortcuts();
    void loadLabels();
    void loadMeta();
    void loadAnnotations();
    void loadFrame(int frame);
    void setFrame(int frame);
    void showGoToFrameDialog();
    void requestFrame(int frame);

    void refreshObjects();
    void updateSelectionUi();
    void updateActions();
    void ensureVisibleActiveLabel();
    void updateTitle();
    void setStatus(const QString& message, bool error = false);
    void showToast(const QString& message, bool isError = false, int durationMs = 3000);
    void setTool(int tool);
    void activateTool(CanvasTool tool);

    void saveRemote(std::function<void(bool)> done = {}, bool silent = false);
    void saveLocalSnapshot();
    void copyLabel();
    void pasteLabel();
    void stepActiveLabel(int step);
    void copyAnnotations();
    void pasteAnnotations();
    enum class LabelShortcutMode { Ctrl, Alt, Tag };
    const Label* labelForNumberShortcut(int digit, bool altBinding) const;
    void applyLabelShortcut(int digit, LabelShortcutMode mode);
    void scheduleAutoKey(bool draw);
    void dispatchAutoKey(Qt::Key key);
    void showHotkeyDialog();
    void showGuideDialog();
    void updateFrameNav();
    void showNewLabelDialog();
    void chooseAutoAnnotationClass();
    void detectRegion(const QImage& crop, const QRect& region);
    void cancelDetection();
    void showDoorDetector();
    void showLabelContextMenu(const QString& key, const QPoint& globalPos);
    void showGrowDialog(bool selectedOnly);
    void showMoveDialog();
    void showRelabelDialog(bool selectedOnly = false);
    void showDeleteDialog();
    void deleteSelection();
    void rotateSelection(double degrees);
    int changeSelectionLabel(int labelId);
    void changeAttributes(const QVector<AttributeValue>& attributes);
    void changeOccluded(bool occluded);

    [[nodiscard]] QString selectedKey() const;
    [[nodiscard]] int firstFrame() const;
    [[nodiscard]] int lastFrame() const;

    Job job_;
    AnnotationsApi* annotations_;
    JobsApi* jobs_;
    LabelsApi* labelsApi_;
    MediaService* media_;
    RecoveryStore* recovery_;
    LocalStore* store_;

    AnnotationModel* model_ = nullptr;
    AnnotationCanvas* canvas_ = nullptr;
    LabelPanel* labelPanel_ = nullptr;
    QListWidget* objectList_ = nullptr;
    QLabel* objectCountLabel_ = nullptr;
    QLabel* titleLabel_ = nullptr;
    QLabel* statusLabel_ = nullptr;
    QLabel* dirtyLabel_ = nullptr;
    QSpinBox* pageSpin_ = nullptr;
    QLabel* pageTotalLabel_ = nullptr;
    QLabel* frameNavLabel_ = nullptr;
    ToastWidget* toast_ = nullptr;
    QToolBar* toolbar_ = nullptr;
    QSplitter* splitter_ = nullptr;
    QWidget* sidePanel_ = nullptr;
    QList<int> sidebarSizes_;
    QToolButton* sidebarToggle_ = nullptr;
    QAction* saveAction_ = nullptr;
    QAction* undoAction_ = nullptr;
    QAction* redoAction_ = nullptr;
    QAction* deleteAction_ = nullptr;
    QAction* rotateAction_ = nullptr;
    QAction* previousFrameAction_ = nullptr;
    QAction* nextFrameAction_ = nullptr;
    QAction* relabelSelectionAction_ = nullptr;
    QActionGroup* toolGroup_ = nullptr;
    QAction* newLabelAction_ = nullptr;
    QAction* copyLabelAction_ = nullptr;
    QAction* pasteLabelAction_ = nullptr;
    QAction* boxSelectAction_ = nullptr;
    QCheckBox* multiLabelBox_ = nullptr;
    QTimer* autosaveTimer_ = nullptr;
    QTimer* snapshotTimer_ = nullptr;
    QTimer* frameDebounce_ = nullptr;
    QTimer* autoDrawTimer_ = nullptr;
    QTimer* autoPasteTimer_ = nullptr;
    QCheckBox* autoDrawBox_ = nullptr;
    QSpinBox* autoDrawDelaySpin_ = nullptr;
    QCheckBox* autoPasteBox_ = nullptr;
    QSpinBox* autoPasteDelaySpin_ = nullptr;
    RequestHandle* frameRequest_ = nullptr;
    quint64 frameGeneration_ = 0;
    quint64 lastSavedRevision_ = 0;

    QVector<Label> labels_;
    CopiedTemplate copiedTemplate_;
    QVector<CopiedTemplate> copiedTemplates_;
    int copiedLabelId_ = 0;
    bool loadingAnnotations_ = false;
    quint64 labelGeneration_ = 0;
    bool annotationsLoaded_ = false;
    bool saving_ = false;
    bool snapshotBusy_ = false;
    bool snapshotPending_ = false;
    bool recoveryChecked_ = false;
    int requestedFrame_ = -1;
    int displayedFrame_ = -1;
    quint64 detectionGeneration_ = 0;
    int autoAnnotationLabel_ = 0;
    int doorAnnotationLabel_ = 0;
    QString autoAnnotationMode_;
    bool continuousDetection_ = false;
    bool resumeDetection_ = false;
    QAction* autoAnnotateAction_ = nullptr;
    QProcess* detectorProcess_ = nullptr;
    QPointer<DoorDetectorDialog> doorDetector_;
    bool selectingDoorRegion_ = false;
    int frameCount_ = 1;
    QPointer<QDialog> growDialog_;
    QPointer<QDialog> growSelectedDialog_;
};

} // namespace cvat
