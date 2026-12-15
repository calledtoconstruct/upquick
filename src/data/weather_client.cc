#include "data/weather_client.h"

#include <QMetaObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QThread>
#include <QUrl>
#include <QVariant>

#include <memory>
#include <utility>

namespace {

constexpr int kTimeoutMs = 3000;
constexpr int kBodyCap = 65536;

struct Inflight {
    QByteArray body;
    bool oversized = false;
    std::string place;
    CivilTime local;
    std::function<void(WeatherSnapshot)> done;
};

void finish_reply(QNetworkReply *reply, const std::shared_ptr<Inflight> &state)
{
    WeatherSnapshot snapshot = weather_unavailable(0);
    const QVariant status_value = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute);
    const int status = status_value.isValid() ? status_value.toInt() : 0;
    const bool redirect = status >= 300 && status < 400;
    if (!state->oversized && !redirect && status == 200 && reply->error() == QNetworkReply::NoError) {
        state->body += reply->readAll();
        if (state->body.size() > kBodyCap)
            snapshot = weather_unavailable(0);
        else
            snapshot = weather_from_body(state->body.toStdString(), state->place, state->local, 0);
    }
    state->body.clear();
    auto done = std::move(state->done);
    reply->deleteLater();
    if (done)
        done(std::move(snapshot));
}

void fetch_on_worker(QObject *worker,
                     double latitude,
                     double longitude,
                     std::string place,
                     CivilTime local,
                     std::function<void(WeatherSnapshot)> done)
{
    const std::string url = weather_forecast_url(latitude, longitude);
    const QUrl parsed = QUrl(QString::fromStdString(url));
    if (!weather_url_allowed(url) || parsed.scheme() != QStringLiteral("https")
        || parsed.host() != QStringLiteral("api.open-meteo.com")) {
        if (done)
            done(weather_unavailable(0));
        return;
    }

    auto *nam = worker->findChild<QNetworkAccessManager *>();
    if (nam == nullptr)
        nam = new QNetworkAccessManager(worker);

    QNetworkRequest request(parsed);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         static_cast<int>(QNetworkRequest::ManualRedirectPolicy));
    request.setTransferTimeout(kTimeoutMs);
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("upquick"));
    QNetworkReply *reply = nam->get(request);
    auto state = std::make_shared<Inflight>();
    state->place = std::move(place);
    state->local = local;
    state->done = std::move(done);

    QObject::connect(reply, &QNetworkReply::metaDataChanged, reply, [reply, state]() {
        if (state->oversized)
            return;
        const QVariant length = reply->header(QNetworkRequest::ContentLengthHeader);
        if (length.isValid() && length.toLongLong() > kBodyCap) {
            state->oversized = true;
            state->body.clear();
            reply->abort();
        }
    });
    QObject::connect(reply, &QNetworkReply::readyRead, reply, [reply, state]() {
        if (state->oversized)
            return;
        state->body += reply->readAll();
        if (state->body.size() > kBodyCap) {
            state->oversized = true;
            state->body.clear();
            reply->abort();
        }
    });
    QObject::connect(reply, &QNetworkReply::finished, reply, [reply, state]() {
        finish_reply(reply, state);
    });
    const QVariant length = reply->header(QNetworkRequest::ContentLengthHeader);
    if (length.isValid() && length.toLongLong() > kBodyCap) {
        state->oversized = true;
        state->body.clear();
        reply->abort();
    }
}

} // namespace

WeatherClient::WeatherClient(QObject *parent)
    : QObject(parent)
{
    thread_ = new QThread;
    worker_ = new QObject;
    worker_->moveToThread(thread_);
    thread_->start();
}

WeatherClient::~WeatherClient()
{
    alive_ = false;
    if (thread_ == nullptr)
        return;
    if (thread_->isRunning() && worker_ != nullptr) {
        QThread *gui = thread();
        QMetaObject::invokeMethod(
            worker_,
            [worker = worker_, gui]() {
                const auto replies = worker->findChildren<QNetworkReply *>();
                for (QNetworkReply *reply : replies)
                    reply->abort();
                worker->moveToThread(gui);
            },
            Qt::BlockingQueuedConnection);
        thread_->quit();
        thread_->wait(kTimeoutMs + 1000);
    }
    delete worker_;
    worker_ = nullptr;
    delete thread_;
    thread_ = nullptr;
}

void WeatherClient::request(double latitude,
                            double longitude,
                            std::string place,
                            CivilTime local,
                            std::function<void(WeatherSnapshot)> done)
{
    if (!alive_ || worker_ == nullptr)
        return;
    QObject *worker = worker_;
    QMetaObject::invokeMethod(
        worker_,
        [this, worker, latitude, longitude, place = std::move(place), local, done = std::move(done)]() mutable {
            fetch_on_worker(worker, latitude, longitude, std::move(place), local,
                            [this, done = std::move(done)](WeatherSnapshot snapshot) mutable {
                                if (!alive_)
                                    return;
                                QMetaObject::invokeMethod(
                                    this,
                                    [done = std::move(done), snapshot = std::move(snapshot)]() mutable {
                                        if (done)
                                            done(std::move(snapshot));
                                    },
                                    Qt::QueuedConnection);
                            });
        },
        Qt::QueuedConnection);
}
