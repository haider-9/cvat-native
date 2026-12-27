#include "cvatnative/ui/DoorDetectorDialog.h"

#include "cvatnative/annotation/AnnotationModel.h"
#include "cvatnative/core/Credentials.h"
#include "cvatnative/ui/AnnotationCanvas.h"

#include <QBuffer>
#include <QComboBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QIcon>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPixmap>
#include <QPushButton>
#include <QRegularExpression>
#include <QSettings>
#include <QSpinBox>
#include <QTimer>
#include <QUrlQuery>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <utility>

namespace cvat {
namespace {
QSettings detectorSettings()
{
    return QSettings(QSettings::IniFormat, QSettings::UserScope,
                     QStringLiteral("cvat-native"), QStringLiteral("cvat-native"));
}
const QString credentialService = QStringLiteral("https://detect.roboflow.com");
const QString credentialUser = QStringLiteral("door-detector");
}

DoorDetectorDialog::DoorDetectorDialog(AnnotationCanvas* canvas, AnnotationModel* model,
                                       const QVector<Label>& labels, int frame, QWidget* parent)
    : QDialog(parent), canvas_(canvas), model_(model), frame_(frame), image_(canvas->frameImage()),
      region_(image_.rect()), network_(new QNetworkAccessManager(this))
{
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowTitle(QStringLiteral("Door detector"));
    resize(440, 650);
    auto settings = detectorSettings();
    auto* layout = new QVBoxLayout(this);
    auto* form = new QFormLayout;
    mode_ = new QComboBox(this);
    mode_->addItem(QStringLiteral("Roboflow cloud"), QStringLiteral("cloud"));
    mode_->addItem(QStringLiteral("Local server"), QStringLiteral("local"));
    mode_->setCurrentIndex(settings.value(QStringLiteral("doorDetector/mode"), QStringLiteral("cloud")).toString() == QStringLiteral("local") ? 1 : 0);
    server_ = new QLineEdit(settings.value(QStringLiteral("doorDetector/server"), QStringLiteral("http://localhost:9001")).toString(), this);
    modelId_ = new QLineEdit(settings.value(QStringLiteral("doorDetector/model"), QStringLiteral("floor-plans-500-jbmh9/1")).toString(), this);
    apiKey_ = new QLineEdit(this);
    apiKey_->setEchoMode(QLineEdit::Password);
    apiKey_->setPlaceholderText(QStringLiteral("Enter API key"));
    savedApiKey_ = CredentialStore::instance().load(credentialService, credentialUser).value_or(QString());
    auto* keyControls = new QWidget(this);
    auto* keyLayout = new QVBoxLayout(keyControls);
    keyLayout->setContentsMargins(0, 0, 0, 0);
    keyState_ = new QLabel(keyControls);
    auto* keyRow = new QHBoxLayout;
    keySave_ = new QPushButton(QStringLiteral("Save"), keyControls);
    keyChange_ = new QPushButton(QStringLiteral("Change"), keyControls);
    keyCancel_ = new QPushButton(QStringLiteral("Cancel"), keyControls);
    keyRemove_ = new QPushButton(QStringLiteral("Remove key"), keyControls);
    keyRow->addWidget(apiKey_, 1);
    keyRow->addWidget(keySave_);
    keyRow->addWidget(keyChange_);
    keyRow->addWidget(keyCancel_);
    keyRow->addWidget(keyRemove_);
    keyLayout->addWidget(keyState_);
    keyLayout->addLayout(keyRow);
    label_ = new QComboBox(this);
    label_->addItem(QStringLiteral("Skip / choose a label"), 0);
    for (const auto& label : labels) {
        if (!label.hasParent && (label.type == QStringLiteral("any") || label.type == QStringLiteral("rectangle"))) {
            label_->addItem(label.name, label.id);
        }
    }
    const QString savedLabel = settings.value(QStringLiteral("doorDetector/label")).toString();
    int index = label_->findText(savedLabel, Qt::MatchFixedString);
    if (index < 1) index = label_->findText(QStringLiteral("door"), Qt::MatchFixedString);
    if (index > 0) label_->setCurrentIndex(index);
    threshold_ = new QSpinBox(this);
    threshold_->setRange(0, 100);
    threshold_->setSuffix(QStringLiteral("%"));
    threshold_->setValue(settings.value(QStringLiteral("doorDetector/threshold"), 50).toInt());
    form->addRow(QStringLiteral("Mode"), mode_);
    form->addRow(QStringLiteral("Local server"), server_);
    form->addRow(QStringLiteral("Model ID"), modelId_);
    form->addRow(QStringLiteral("Roboflow API key"), keyControls);
    form->addRow(QStringLiteral("Door label"), label_);
    form->addRow(QStringLiteral("Confidence"), threshold_);
    layout->addLayout(form);
    credentialInfo_ = new QLabel(this);
    credentialInfo_->setWordWrap(true);
    layout->addWidget(credentialInfo_);
    auto* privacy = new QLabel(QStringLiteral("Cloud mode sends the image to Roboflow. Local mode uses a server on this computer."), this);
    privacy->setWordWrap(true);
    layout->addWidget(privacy);
    area_ = new QLabel(this);
    layout->addWidget(area_);
    auto* areaButtons = new QHBoxLayout;
    auto* select = new QPushButton(QStringLiteral("Select area"), this);
    auto* whole = new QPushButton(QStringLiteral("Whole frame"), this);
    areaButtons->addWidget(select);
    areaButtons->addWidget(whole);
    layout->addLayout(areaButtons);
    auto* detect = new QPushButton(QStringLiteral("Detect on this frame"), this);
    layout->addWidget(detect);
    list_ = new QListWidget(this);
    list_->setIconSize(QSize(64, 64));
    layout->addWidget(list_, 1);
    auto* actions = new QHBoxLayout;
    auto* accept = new QPushButton(QStringLiteral("Accept"), this);
    auto* reject = new QPushButton(QStringLiteral("Reject"), this);
    auto* acceptAll = new QPushButton(QStringLiteral("Accept shown"), this);
    auto* rejectAll = new QPushButton(QStringLiteral("Reject shown"), this);
    for (auto* button : {accept, reject, acceptAll, rejectAll}) actions->addWidget(button);
    layout->addLayout(actions);
    status_ = new QLabel(this);
    status_->setWordWrap(true);
    layout->addWidget(status_);
    connect(keySave_, &QPushButton::clicked, this, &DoorDetectorDialog::saveApiKey);
    connect(apiKey_, &QLineEdit::returnPressed, this, &DoorDetectorDialog::saveApiKey);
    connect(keyChange_, &QPushButton::clicked, this, [this]() { setKeyEditing(true); apiKey_->setFocus(); });
    connect(keyCancel_, &QPushButton::clicked, this, [this]() { setKeyEditing(false); credentialInfo_->clear(); });
    connect(keyRemove_, &QPushButton::clicked, this, &DoorDetectorDialog::removeApiKey);
    connect(select, &QPushButton::clicked, this, [this]() { emit selectRegionRequested(); });
    connect(whole, &QPushButton::clicked, this, [this]() { setRegion(image_.rect()); });
    connect(detect, &QPushButton::clicked, this, &DoorDetectorDialog::runDetection);
    connect(threshold_, &QSpinBox::valueChanged, this, [this](int value) {
        auto settings = detectorSettings(); settings.setValue(QStringLiteral("doorDetector/threshold"), value); refresh();
    });
    connect(accept, &QPushButton::clicked, this, [this]() { review(true, false); });
    connect(reject, &QPushButton::clicked, this, [this]() { review(false, false); });
    connect(acceptAll, &QPushButton::clicked, this, [this]() { review(true, true); });
    connect(rejectAll, &QPushButton::clicked, this, [this]() { review(false, true); });
    setKeyEditing(savedApiKey_.isEmpty());
    setRegion(image_.rect());
}

DoorDetectorDialog::~DoorDetectorDialog()
{
    if (reply_) { disconnect(reply_, nullptr, this, nullptr); reply_->abort(); }
    canvas_->setSuggestionBoxes({});
}

void DoorDetectorDialog::setRegion(const QRect& region)
{
    region_ = region.intersected(image_.rect());
    area_->setText(region_ == image_.rect() ? QStringLiteral("Whole frame") :
        QStringLiteral("Selected area: %1 × %2 pixels").arg(region_.width()).arg(region_.height()));
}

void DoorDetectorDialog::setKeyEditing(bool editing)
{
    keyEditing_ = editing;
    apiKey_->clear();
    apiKey_->setVisible(editing);
    keySave_->setVisible(editing);
    keyChange_->setVisible(!editing && !savedApiKey_.isEmpty());
    keyCancel_->setVisible(editing && !savedApiKey_.isEmpty());
    keyRemove_->setVisible(editing && !savedApiKey_.isEmpty());
    keyState_->setText(savedApiKey_.isEmpty() ? QStringLiteral("No API key saved")
                                            : QStringLiteral("API key saved"));
}

void DoorDetectorDialog::saveApiKey()
{
    const QString key = apiKey_->text().trimmed();
    if (key.isEmpty()) {
        credentialInfo_->setText(QStringLiteral("Enter an API key before saving."));
        return;
    }
    const auto result = CredentialStore::instance().store(credentialService, credentialUser, key);
    if (!result.ok) {
        credentialInfo_->setText(QStringLiteral("Could not save API key: %1").arg(result.message));
        return;
    }
    savedApiKey_ = key;
    credentialInfo_->setText(result.secure ? QString() : result.message);
    setKeyEditing(false);
}

void DoorDetectorDialog::removeApiKey()
{
    auto& store = CredentialStore::instance();
    if (!store.erase(credentialService, credentialUser) || store.load(credentialService, credentialUser).has_value()) {
        credentialInfo_->setText(QStringLiteral("Could not remove the saved API key."));
        return;
    }
    savedApiKey_.clear();
    credentialInfo_->clear();
    setKeyEditing(true);
}

bool DoorDetectorDialog::saveSettings()
{
    const bool local = mode_->currentData().toString() == QStringLiteral("local");
    const QRegularExpression localPattern(QStringLiteral("^https?://(localhost|127\\.0\\.0\\.1)(:[0-9]+)?/?$"), QRegularExpression::CaseInsensitiveOption);
    const QRegularExpression modelPattern(QStringLiteral("^[\\w.-]+/[0-9]+$"));
    if (local && !localPattern.match(server_->text().trimmed()).hasMatch()) {
        status_->setText(QStringLiteral("Local server must be localhost or 127.0.0.1.")); return false;
    }
    if (!modelPattern.match(modelId_->text().trimmed()).hasMatch()) {
        status_->setText(QStringLiteral("Invalid model ID; use a name/version such as floor-plans-500-jbmh9/1.")); return false;
    }
    if (!local && (savedApiKey_.isEmpty() || keyEditing_)) {
        status_->setText(QStringLiteral("Save an API key, or cancel the change, before running cloud detection.")); return false;
    }
    auto settings = detectorSettings();
    settings.setValue(QStringLiteral("doorDetector/mode"), mode_->currentData());
    settings.setValue(QStringLiteral("doorDetector/server"), server_->text().trimmed());
    settings.setValue(QStringLiteral("doorDetector/model"), modelId_->text().trimmed());
    settings.setValue(QStringLiteral("doorDetector/label"), label_->currentIndex() > 0 ? label_->currentText() : QString());
    return true;
}

void DoorDetectorDialog::runDetection()
{
    if (reply_) { status_->setText(QStringLiteral("Detection is already running.")); return; }
    if (model_->currentFrame() != frame_ || region_.isEmpty() || !saveSettings()) return;
    QByteArray png;
    QBuffer buffer(&png);
    if (!buffer.open(QIODevice::WriteOnly) || !image_.copy(region_).save(&buffer, "PNG")) {
        status_->setText(QStringLiteral("Could not encode the frame.")); return;
    }
    const bool local = mode_->currentData().toString() == QStringLiteral("local");
    QString base = local ? server_->text().trimmed() : credentialService;
    while (base.endsWith(QLatin1Char('/'))) base.chop(1);
    QUrl url(base + QLatin1Char('/') + modelId_->text().trimmed());
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("api_key"), local ? QString() : savedApiKey_);
    query.addQueryItem(QStringLiteral("confidence"), QStringLiteral("0.01"));
    query.addQueryItem(QStringLiteral("format"), QStringLiteral("json"));
    url.setQuery(query);
    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/x-www-form-urlencoded"));
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    const QRect requestRegion = region_;
    reply_ = network_->post(request, png.toBase64());
    auto* reply = reply_.data();
    auto* timer = new QTimer(reply);
    timer->setSingleShot(true);
    connect(timer, &QTimer::timeout, reply, &QNetworkReply::abort);
    timer->start(120000);
    status_->setText(QStringLiteral("Detecting…"));
    connect(reply, &QNetworkReply::finished, this, [this, reply, requestRegion]() {
        reply_ = nullptr;
        const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (reply->error() != QNetworkReply::NoError || code < 200 || code >= 300) {
            status_->setText(QStringLiteral("Detection failed (HTTP %1): %2").arg(code).arg(reply->errorString()));
            reply->deleteLater(); return;
        }
        QJsonParseError error;
        const auto document = QJsonDocument::fromJson(reply->readAll(), &error);
        reply->deleteLater();
        if (model_->currentFrame() != frame_ || error.error != QJsonParseError::NoError || !document.isObject() || !document.object().value(QStringLiteral("predictions")).isArray()) {
            status_->setText(QStringLiteral("The detector returned an invalid response.")); return;
        }
        const auto object = document.object();
        const auto img = object.value(QStringLiteral("image")).toObject();
        const double width = img.value(QStringLiteral("width")).toDouble(requestRegion.width());
        const double height = img.value(QStringLiteral("height")).toDouble(requestRegion.height());
        if (!std::isfinite(width) || !std::isfinite(height) || width <= 0 || height <= 0) {
            status_->setText(QStringLiteral("The detector returned invalid image dimensions.")); return;
        }
        QVector<Suggestion> found;
        for (const auto& value : object.value(QStringLiteral("predictions")).toArray()) {
            const auto p = value.toObject();
            if (p.value(QStringLiteral("class")).toString() != QStringLiteral("door")) continue;
            const auto x = p.value(QStringLiteral("x")); const auto y = p.value(QStringLiteral("y"));
            const auto w = p.value(QStringLiteral("width")); const auto h = p.value(QStringLiteral("height"));
            const auto c = p.value(QStringLiteral("confidence"));
            if (!x.isDouble() || !y.isDouble() || !w.isDouble() || !h.isDouble() || !c.isDouble()) continue;
            const double cx = x.toDouble(), cy = y.toDouble(), bw = w.toDouble(), bh = h.toDouble(), confidence = c.toDouble();
            if (!std::isfinite(cx) || !std::isfinite(cy) || !std::isfinite(bw) || !std::isfinite(bh) || !std::isfinite(confidence) || bw <= 0 || bh <= 0 || confidence < 0 || confidence > 1) continue;
            QRectF box((cx - bw / 2) * requestRegion.width() / width, (cy - bh / 2) * requestRegion.height() / height,
                       bw * requestRegion.width() / width, bh * requestRegion.height() / height);
            box = box.intersected(QRectF(0, 0, requestRegion.width(), requestRegion.height())).translated(requestRegion.topLeft());
            if (!box.isEmpty()) found.append({box, confidence, 0});
        }
        suggestions_ = std::move(found);
        refresh();
        status_->setText(suggestions_.isEmpty() ? QStringLiteral("No doors found.") : QStringLiteral("Review the suggestions before adding them."));
    });
}

void DoorDetectorDialog::refresh()
{
    list_->clear();
    QVector<QRectF> boxes;
    for (int i = 0; i < suggestions_.size(); ++i) {
        const auto& s = suggestions_[i];
        if (s.state == 2 || s.confidence * 100 < threshold_->value()) continue;
        const auto thumb = image_.copy(s.box.toAlignedRect().intersected(image_.rect())).scaled(64, 64, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        auto* item = new QListWidgetItem(QIcon(QPixmap::fromImage(thumb)),
            QStringLiteral("Door · %1% %2").arg(qRound(s.confidence * 100)).arg(s.state == 1 ? QStringLiteral("· Added") : QString()), list_);
        item->setData(Qt::UserRole, i);
        if (s.state == 0) boxes.append(s.box);
    }
    canvas_->setSuggestionBoxes(boxes);
}

void DoorDetectorDialog::review(bool accept, bool all)
{
    if (model_->currentFrame() != frame_) { status_->setText(QStringLiteral("The frame has changed.")); return; }
    QVector<int> indices;
    if (all) {
        for (int i = 0; i < suggestions_.size(); ++i)
            if (suggestions_[i].state == 0 && suggestions_[i].confidence * 100 >= threshold_->value()) indices.append(i);
    } else if (list_->currentItem()) {
        const int i = list_->currentItem()->data(Qt::UserRole).toInt();
        if (i >= 0 && i < suggestions_.size() && suggestions_[i].state == 0) indices.append(i);
    }
    if (indices.isEmpty()) { status_->setText(QStringLiteral("Select a pending suggestion first.")); return; }
    QVector<Shape> shapes;
    if (accept) {
        const int labelId = label_->currentData().toInt();
        const auto* label = model_->label(labelId);
        if (!label || label->hasParent || (label->type != QStringLiteral("any") && label->type != QStringLiteral("rectangle"))) {
            status_->setText(QStringLiteral("Choose a compatible door label first.")); return;
        }
        for (int i : indices) {
            const auto& box = suggestions_[i].box;
            Shape shape; shape.labelId = labelId; shape.type = QStringLiteral("rectangle"); shape.source = QStringLiteral("auto");
            shape.points = {box.left(), box.top(), box.right(), box.bottom()};
            shapes.append(std::move(shape));
        }
        model_->addShapes(shapes);
        auto settings = detectorSettings(); settings.setValue(QStringLiteral("doorDetector/label"), label->name);
    }
    for (int i : indices) suggestions_[i].state = accept ? 1 : 2;
    refresh();
    status_->setText(accept ? QStringLiteral("Added %1 boxes. Save to send them to CVAT.").arg(indices.size())
                            : QStringLiteral("Rejected %1 suggestions.").arg(indices.size()));
}
}
