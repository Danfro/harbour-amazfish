/*
 * Copyright (C) 2013 Lucien XU <sfietkonstantin@free.fr>
 *
 * You may use this file under the terms of the BSD license as follows:
 *
 * "Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are
 * met:
 *   * Redistributions of source code must retain the above copyright
 *     notice, this list of conditions and the following disclaimer.
 *   * Redistributions in binary form must reproduce the above copyright
 *     notice, this list of conditions and the following disclaimer in
 *     the documentation and/or other materials provided with the
 *     distribution.
 *   * The names of its contributors may not be used to endorse or promote
 *     products derived from this software without specific prior written
 *     permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
 * A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
 * OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
 * LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE."
 */

#include "currentweather.h"

#include <QtCore/QDebug>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonObject>
#include <QtCore/QUrl>
#include <QtCore/QUrlQuery>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkReply>
#include <QtNetwork/QNetworkRequest>

namespace {

const double KELVIN = 273.15;
const int FORECAST_DAYS = 7; // with today

struct Condition {
    int code; // OpenWeatherMap condition code
    const char *icon; // OpenWeatherMap icon without the day or night letter
    const char *description;
};

// Open-Meteo sends WMO codes: open-meteo.com/en/docs. The watches and the UI know the OpenWeatherMap codes and icons.
Condition conditionFromWmo(int wmoCode)
{
    switch (wmoCode) {
    case 0:
        return { 800, "01", "clear sky" };
    case 1:
        return { 801, "02", "few clouds" };
    case 2:
        return { 802, "03", "scattered clouds" };
    case 3:
        return { 804, "04", "overcast clouds" };
    case 45:
    case 48: // rime fog
        return { 741, "50", "fog" };
    case 51:
        return { 300, "09", "light drizzle" };
    case 53:
        return { 301, "09", "drizzle" };
    case 55:
        return { 302, "09", "heavy drizzle" };
    case 56: // freezing drizzle
    case 57:
    case 66:
    case 67:
        return { 511, "13", "freezing rain" };
    case 61:
        return { 500, "10", "light rain" };
    case 63:
        return { 501, "10", "moderate rain" };
    case 65:
        return { 502, "10", "heavy rain" };
    case 71:
    case 77: // snow grains
        return { 600, "13", "light snow" };
    case 73:
        return { 601, "13", "snow" };
    case 75:
        return { 602, "13", "heavy snow" };
    case 80:
        return { 520, "09", "light shower rain" };
    case 81:
        return { 521, "09", "shower rain" };
    case 82:
        return { 522, "09", "heavy shower rain" };
    case 85:
        return { 620, "13", "light shower snow" };
    case 86:
        return { 622, "13", "heavy shower snow" };
    case 95:
        return { 211, "11", "thunderstorm" };
    case 96: // OpenWeatherMap has no thunderstorm with hail
        return { 201, "11", "thunderstorm with hail" };
    case 99:
        return { 202, "11", "thunderstorm with heavy hail" };
    default:
        qDebug() << "Unknown WMO weather code" << wmoCode;
        return { 0, "", "" };
    }
}

QString iconName(const Condition &condition, bool isDay)
{
    const QString icon = QLatin1String(condition.icon);
    return icon.isEmpty() ? icon : icon + QLatin1String(isDay ? "d" : "n");
}

uint8_t toUint8(double value)
{
    return static_cast<uint8_t>(qBound(0, qRound(value), 255));
}

} // namespace

CurrentWeather::CurrentWeather(QObject *parent) :
    QObject(parent)
{    
    network = new QNetworkAccessManager(this);
}

City * CurrentWeather::city() const
{
    return m_city;
}

void CurrentWeather::setCity(City *c)
{
    m_city = c;
}

qreal CurrentWeather::temperature() const
{
    return m_temperature;
}

void CurrentWeather::refresh()
{
    if (!m_city) {
        qDebug() << Q_FUNC_INFO << "No city set!";
        return;
    }

    qDebug() << Q_FUNC_INFO << "Refreshing weather " << m_city->name();

    request();
}

void CurrentWeather::request()
{
    if (m_reply) {
        m_reply->disconnect();
        m_reply->abort();
        m_reply->deleteLater();
        m_reply = nullptr;
    }

    QUrlQuery query;
    query.addQueryItem(QLatin1String("latitude"), QString::number(double(m_city->latitude()), 'f', 4));
    query.addQueryItem(QLatin1String("longitude"), QString::number(double(m_city->longitude()), 'f', 4));
    query.addQueryItem(QLatin1String("timeformat"), QLatin1String("unixtime"));
    query.addQueryItem(QLatin1String("timezone"), QLatin1String("auto")); // days start at midnight in the city
    query.addQueryItem(QLatin1String("wind_speed_unit"), QLatin1String("ms"));
    query.addQueryItem(QLatin1String("forecast_days"), QString::number(FORECAST_DAYS));
    query.addQueryItem(QLatin1String("current"),
                       QLatin1String("temperature_2m,relative_humidity_2m,is_day,weather_code,cloud_cover,"
                                     "wind_speed_10m,wind_direction_10m"));
    query.addQueryItem(QLatin1String("hourly"),
                       QLatin1String("temperature_2m,relative_humidity_2m,precipitation_probability,weather_code,"
                                     "wind_speed_10m,wind_direction_10m"));
    query.addQueryItem(QLatin1String("daily"),
                       QLatin1String("temperature_2m_min,temperature_2m_max,sunrise,sunset,rain_sum,showers_sum,"
                                     "snowfall_sum,precipitation_probability_max,wind_speed_10m_min,"
                                     "wind_speed_10m_max,relative_humidity_2m_mean,pressure_msl_mean,"
                                     "cloud_cover_mean"));

    QUrl url(QLatin1String("https://api.open-meteo.com/v1/forecast"));
    url.setQuery(query);

    m_reply = network->get(QNetworkRequest(url));
    connect(m_reply, &QNetworkReply::finished, this, &CurrentWeather::slotFinished);
}

void CurrentWeather::slotFinished()
{
    const QNetworkReply::NetworkError error = m_reply->error();
    const QByteArray reply = m_reply->readAll();
    m_reply->deleteLater();
    m_reply = nullptr;

    if (error != QNetworkReply::NoError) {
        // Not the error text: it has the url with the location
        qDebug() << Q_FUNC_INFO << "Weather request failed:" << error;
        return;
    }

    if (!handleReply(reply)) {
        qDebug() << Q_FUNC_INFO << "Unexpected weather data";
        return;
    }

    emit ready();
}

bool CurrentWeather::handleReply(const QByteArray &reply)
{
    const QJsonObject object = QJsonDocument::fromJson(reply).object();
    const QJsonObject current = object.value("current").toObject();
    const QJsonObject daily = object.value("daily").toObject();

    if (!current.value("temperature_2m").isDouble() || daily.value("time").toArray().isEmpty()) {
        return false;
    }

    m_dateTime = current.value("time").toVariant().toLongLong();
    m_temperature = current.value("temperature_2m").toDouble() + KELVIN;
    m_humidity = qRound(current.value("relative_humidity_2m").toDouble());
    m_clouds = qRound(current.value("cloud_cover").toDouble());
    m_windSpeed = current.value("wind_speed_10m").toDouble();
    m_windDeg = current.value("wind_direction_10m").toDouble();

    const Condition condition = conditionFromWmo(current.value("weather_code").toInt(-1));
    m_weatherCode = condition.code;
    m_description = QLatin1String(condition.description);
    m_weatherIcon = iconName(condition, current.value("is_day").toInt(1) != 0);

    const QJsonObject hourly = object.value("hourly").toObject();
    handleHourly(hourly);
    handleDaily(daily, hourly);
    return true;
}

void CurrentWeather::handleHourly(const QJsonObject &hourly)
{
    const QJsonArray times = hourly.value("time").toArray();
    const QJsonArray temperatures = hourly.value("temperature_2m").toArray();
    const QJsonArray humidities = hourly.value("relative_humidity_2m").toArray();
    const QJsonArray probabilities = hourly.value("precipitation_probability").toArray();
    const QJsonArray codes = hourly.value("weather_code").toArray();
    const QJsonArray windSpeeds = hourly.value("wind_speed_10m").toArray();
    const QJsonArray windDirections = hourly.value("wind_direction_10m").toArray();

    m_hours.clear();
    for (int i = 0; i < times.size(); ++i) {
        if (!temperatures.at(i).isDouble()) {
            continue; // no data for this hour
        }

        Hour hour;
        hour.setDateTime(times.at(i).toVariant().toLongLong());
        hour.setTemperature(temperatures.at(i).toDouble() + KELVIN);
        hour.setHumidity(qRound(humidities.at(i).toDouble()));
        hour.setPrecipProbability(probabilities.at(i).toDouble() / 100.0);
        hour.setWeatherCode(conditionFromWmo(codes.at(i).toInt(-1)).code);
        hour.setWindSpeed(windSpeeds.at(i).toDouble());
        hour.setWindDirection(windDirections.at(i).toDouble());
        m_hours << hour;
    }
}

void CurrentWeather::handleDaily(const QJsonObject &daily, const QJsonObject &hourly)
{
    const QJsonArray times = daily.value("time").toArray();
    const QJsonArray minTemperatures = daily.value("temperature_2m_min").toArray();
    const QJsonArray maxTemperatures = daily.value("temperature_2m_max").toArray();

    // Entry 0 is today
    m_minTemperature = minTemperatures.at(0).toDouble() + KELVIN;
    m_maxTemperature = maxTemperatures.at(0).toDouble() + KELVIN;
    m_sunrise = daily.value("sunrise").toArray().at(0).toVariant().toLongLong();
    m_sunset = daily.value("sunset").toArray().at(0).toVariant().toLongLong();

    const auto dailyValue = [&daily](const char *name, int day) {
        return daily.value(QLatin1String(name)).toArray().at(day).toDouble();
    };
    const QJsonArray hourTimes = hourly.value("time").toArray();
    const QJsonArray hourCodes = hourly.value("weather_code").toArray();

    m_forecasts.clear();
    for (int day = 1; day < times.size(); ++day) {
        if (!minTemperatures.at(day).isDouble() || !maxTemperatures.at(day).isDouble()) {
            break; // no data for this day
        }

        // The weather at midday: the daily code of Open-Meteo is the worst one, even for a short shower at night
        const qlonglong midday = times.at(day).toVariant().toLongLong() + 12 * 3600;
        int wmoCode = -1;
        for (int i = 0; i < hourTimes.size(); ++i) {
            if (hourTimes.at(i).toVariant().toLongLong() == midday) {
                wmoCode = hourCodes.at(i).toInt(-1);
                break;
            }
        }
        const Condition condition = conditionFromWmo(wmoCode);

        Forecast f;
        f.setDateTime(midday);
        f.setMinTemperature(minTemperatures.at(day).toDouble() + KELVIN);
        f.setMaxTemperature(maxTemperatures.at(day).toDouble() + KELVIN);
        f.setWeatherCode(condition.code);
        f.setDescription(QLatin1String(condition.description));
        f.setWeatherIcon(iconName(condition, true));
        f.setPrecipProbability(dailyValue("precipitation_probability_max", day) / 100.0);
        f.setRainMMDay(toUint8(dailyValue("rain_sum", day) + dailyValue("showers_sum", day)));
        f.setSnowMMDay(toUint8(dailyValue("snowfall_sum", day) / 0.7)); // 7 cm of snow are 10 mm of water
        f.setWindMinSpeed(toUint8(dailyValue("wind_speed_10m_min", day)));
        f.setWindMaxSpeed(toUint8(dailyValue("wind_speed_10m_max", day)));
        f.setHumidity(toUint8(dailyValue("relative_humidity_2m_mean", day)));
        f.setPressure(qRound(dailyValue("pressure_msl_mean", day)));
        f.setClouds(toUint8(dailyValue("cloud_cover_mean", day)));
        m_forecasts << f;
    }
}

int CurrentWeather::weatherCode() const
{
    return m_weatherCode;
}

QString CurrentWeather::weatherIcon() const
{
    return m_weatherIcon;
}

qreal CurrentWeather::windDeg() const
{
    return m_windDeg;
}

qreal CurrentWeather::windSpeed() const
{
    return m_windSpeed;
}

int CurrentWeather::humidity() const
{
    return m_humidity;
}

int CurrentWeather::clouds() const
{
    return m_clouds;
}

qreal CurrentWeather::minTemperature() const
{
    return m_minTemperature;
}

qreal CurrentWeather::maxTemperature() const
{
    return m_maxTemperature;
}

qlonglong CurrentWeather::dateTime() const
{
    return m_dateTime;
}

qlonglong CurrentWeather::sunrise() const
{
    return m_sunrise;
}

qlonglong CurrentWeather::sunset() const
{
    return m_sunset;
}

QString CurrentWeather::description() const
{
    return m_description;
}

qreal CurrentWeather::Forecast::precipProbability() const
{
    return m_precipProbability;
}

void CurrentWeather::Forecast::setPrecipProbability(qreal pp)
{
    m_precipProbability = pp;
}

qreal CurrentWeather::Forecast::minTemperature() const
{
    return m_minTemperature;
}

void CurrentWeather::Forecast::setMinTemperature(qreal minT)
{
    m_minTemperature = minT;
}

qreal CurrentWeather::Forecast::maxTemperature() const
{
    return m_maxTemperature;
}

void CurrentWeather::Forecast::setWeatherIcon(const QString &wi)
{
    m_weatherIcon = wi;
}

QString CurrentWeather::Forecast::weatherIcon() const
{
    return m_weatherIcon;
}


void CurrentWeather::Forecast::setMaxTemperature(qreal maxT)
{
    m_maxTemperature = maxT;
}

int CurrentWeather::Forecast::weatherCode() const
{
    return m_weatherCode;
}

void CurrentWeather::Forecast::setWeatherCode(int wc)
{
    m_weatherCode = wc;
}

void CurrentWeather::Forecast::setDescription(const QString &d)
{
    m_description = d;
}

void CurrentWeather::Forecast::setDateTime(qlonglong dt)
{
    m_dateTime = dt;
}

uint8_t CurrentWeather::Forecast::rainMMDay() const
{
    return m_rainMMDay;
}

void CurrentWeather::Forecast::setRainMMDay(uint8_t newRainMMDay)
{
    m_rainMMDay = newRainMMDay;
}

uint8_t CurrentWeather::Forecast::snowMMDay() const
{
    return m_snowMMDay;
}

void CurrentWeather::Forecast::setSnowMMDay(uint8_t newSnowMMDay)
{
    m_snowMMDay = newSnowMMDay;
}

uint8_t CurrentWeather::Forecast::clouds() const
{
    return m_clouds;
}

void CurrentWeather::Forecast::setClouds(uint8_t newClouds)
{
    m_clouds = newClouds;
}

uint8_t CurrentWeather::Forecast::humidity() const
{
    return m_humidity;
}

void CurrentWeather::Forecast::setHumidity(uint8_t newHumidity)
{
    m_humidity = newHumidity;
}

int CurrentWeather::Forecast::pressure() const
{
    return m_pressure;
}

void CurrentWeather::Forecast::setPressure(int newPressure)
{
    m_pressure = newPressure;
}

uint8_t CurrentWeather::Forecast::windDirection() const
{
    return m_windDirection;
}

void CurrentWeather::Forecast::setWindDirection(uint8_t newWindDirection)
{
    m_windDirection = newWindDirection;
}

uint8_t CurrentWeather::Forecast::windMaxSpeed() const
{
    return m_windMaxSpeed;
}

void CurrentWeather::Forecast::setWindMaxSpeed(uint8_t newWindMaxSpeed)
{
    m_windMaxSpeed = newWindMaxSpeed;
}

uint8_t CurrentWeather::Forecast::windMinSpeed() const
{
    return m_windMinSpeed;
}

void CurrentWeather::Forecast::setWindMinSpeed(uint8_t newWindMinSpeed)
{
    m_windMinSpeed = newWindMinSpeed;
}

QString CurrentWeather::Forecast::description() const
{
    return m_description;
}

qlonglong CurrentWeather::Forecast::dateTime() const
{
    return m_dateTime;
}

qlonglong CurrentWeather::Hour::dateTime() const
{
    return m_dateTime;
}

void CurrentWeather::Hour::setDateTime(qlonglong dateTime)
{
    m_dateTime = dateTime;
}

qreal CurrentWeather::Hour::temperature() const
{
    return m_temperature;
}

void CurrentWeather::Hour::setTemperature(qreal temperature)
{
    m_temperature = temperature;
}

int CurrentWeather::Hour::humidity() const
{
    return m_humidity;
}

void CurrentWeather::Hour::setHumidity(int humidity)
{
    m_humidity = humidity;
}

qreal CurrentWeather::Hour::windSpeed() const
{
    return m_windSpeed;
}

void CurrentWeather::Hour::setWindSpeed(qreal windSpeed)
{
    m_windSpeed = windSpeed;
}

qreal CurrentWeather::Hour::windDirection() const
{
    return m_windDirection;
}

void CurrentWeather::Hour::setWindDirection(qreal windDirection)
{
    m_windDirection = windDirection;
}

qreal CurrentWeather::Hour::precipProbability() const
{
    return m_precipProbability;
}

void CurrentWeather::Hour::setPrecipProbability(qreal precipProbability)
{
    m_precipProbability = precipProbability;
}

int CurrentWeather::Hour::weatherCode() const
{
    return m_weatherCode;
}

void CurrentWeather::Hour::setWeatherCode(int weatherCode)
{
    m_weatherCode = weatherCode;
}

int CurrentWeather::hourCount() const
{
    return m_hours.size();
}

const CurrentWeather::Hour& CurrentWeather::hour(int h) const
{
    return m_hours.at(h);
}

int CurrentWeather::forecastCount() const
{
    return m_forecasts.size();
}

const CurrentWeather::Forecast& CurrentWeather::forecast(int f) const
{
    return m_forecasts.at(f);
}

QDebug operator<<(QDebug debug, const CurrentWeather::Forecast &forecast)
{
    QDebugStateSaver saver(debug);

    debug.nospace()
        << "Forecast("
        << "dt=" << forecast.dateTime()
        << ", minTemp=" << forecast.minTemperature()
        << ", maxTemp=" << forecast.maxTemperature()
        << ", weatherCode=" << forecast.weatherCode()
        << ", icon=" << forecast.weatherIcon()
        << ", description=" << forecast.description()
        << ", precipProb=" << forecast.precipProbability()
        << ", rainMM=" << forecast.rainMMDay()
        << ", snowMM=" << forecast.snowMMDay()
        << ", clouds=" << forecast.clouds()
        << ", humidity=" << forecast.humidity()
        << ", pressure=" << forecast.pressure()
        << ", windMin=" << forecast.windMinSpeed()
        << ", windMax=" << forecast.windMaxSpeed()
        << ", windDir=" << forecast.windDirection()
        << ")";

    return debug;
}

QDebug operator<<(QDebug debug, const CurrentWeather &weather)
{
    QDebugStateSaver saver(debug);

    debug.nospace()
        << "CurrentWeather("
        << "temp=" << weather.temperature()
        << ", minTemp=" << weather.minTemperature()
        << ", maxTemp=" << weather.maxTemperature()
        << ", weatherCode=" << weather.weatherCode()
        << ", humidity=" << weather.humidity()
        << ", clouds=" << weather.clouds()
        << ", windSpeed=" << weather.windSpeed()
        << ", description=\"" << weather.description() << "\""
        << ", forecasts=" << weather.forecastCount()
        << ")";

    return debug;
}