#pragma once

#include "cvatnative/api/Models.h"
#include <QDialog>
#include <QImage>
#include <QPointer>
#include <QRect>
#include <QVector>

class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QNetworkAccessManager;
class QNetworkReply;
class QPushButton;
class QSpinBox;

namespace cvat {
class AnnotationCanvas;
class AnnotationModel;

class DoorDetectorDialog : public QDialog {
    Q_OBJECT
public:
    DoorDetectorDialog(AnnotationCanvas* canvas, AnnotationModel* model,
                       const QVector<Label>& labels, int frame, QWidget* parent = nullptr);
    ~DoorDetectorDialog() override;
    void setRegion(const QRect& region);
signals:
    void selectRegionRequested();
private:
    struct Suggestion { QRectF box; double confidence; int state = 0; };
    void runDetection();
    void refresh();
    void review(bool accept, bool all);
    bool saveSettings();
    void setKeyEditing(bool editing);
    void saveApiKey();
    void removeApiKey();
    AnnotationCanvas* canvas_;
    AnnotationModel* model_;
    int frame_;
    QImage image_;
    QRect region_;
    QVector<Suggestion> suggestions_;
    QNetworkAccessManager* network_;
    QPointer<QNetworkReply> reply_;
    QComboBox* mode_;
    QComboBox* label_;
    QLineEdit* server_;
    QLineEdit* modelId_;
    QLineEdit* apiKey_;
    QString savedApiKey_;
    bool keyEditing_ = false;
    QLabel* keyState_;
    QPushButton* keySave_;
    QPushButton* keyChange_;
    QPushButton* keyCancel_;
    QPushButton* keyRemove_;
    QSpinBox* threshold_;
    QLabel* area_;
    QLabel* status_;
    QLabel* credentialInfo_;
    QListWidget* list_;
};
}
