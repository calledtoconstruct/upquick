#pragma once

#include "data/time.h"
#include "data/weather.h"

#include <QObject>

#include <atomic>
#include <functional>
#include <string>

class QThread;

// One Open-Meteo GET on a worker thread. The GUI thread does not wait on it.
class WeatherClient : public QObject {
    Q_OBJECT

public:
    explicit WeatherClient(QObject *parent = nullptr);
    ~WeatherClient() override;

    WeatherClient(const WeatherClient &) = delete;
    WeatherClient &operator=(const WeatherClient &) = delete;

    // done runs on the GUI thread. A late destroy drops the callback.
    void request(double latitude,
                 double longitude,
                 std::string place,
                 CivilTime local,
                 std::function<void(WeatherSnapshot)> done);

private:
    QThread *thread_ = nullptr;
    QObject *worker_ = nullptr;
    std::atomic<bool> alive_{true};
};
