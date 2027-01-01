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

#include "citysearchmodel.h"

#include <QtCore/QJsonDocument>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonObject>
#include <QtCore/QJsonValue>
#include <QtCore/QDebug>
#include <QtCore/QLocale>
#include <QtCore/QUrl>
#include <QtCore/QUrlQuery>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkReply>
#include <QtNetwork/QNetworkRequest>

struct CityItem
{
    QString id;
    QString name;
    QString state;
    QString country;
    QString countryCode;
    float lon = 0;
    float lat = 0;
};

CitySearchModel::CitySearchModel(QObject *parent) :
 QAbstractListModel(parent)
{    
    network = new QNetworkAccessManager(this);
}

int CitySearchModel::rowCount(const QModelIndex &parent) const
{
    Q_UNUSED(parent);
    return m_cities.count();
}

QVariant CitySearchModel::data(const QModelIndex &index, int role) const
{
    int row = index.row();
    if (row < 0 || row >= rowCount()) {
        return QVariant();
    }

    const CityItem *city = m_cities.at(row);

    switch (role) {
    case IdRole:
        return city->id;
        break;
    case NameRole:
        return city->name;
        break;
    case StateRole:
        return city->state;
        break;
    case CountryRole:
        return city->country;
        break;
    case CountryCodeRole:
        return city->countryCode;
        break;
    case LongitudeRole:
        return QString::number(city->lon);
        break;
    case LatitudeRole:
        return QString::number(city->lat);
        break;
    default:
        return QVariant();
        break;
    }
}

void CitySearchModel::search(const QString &city)
{
    request(city.trimmed());
}

QHash<int, QByteArray> CitySearchModel::roleNames() const
{
    QHash<int, QByteArray> roles;
    roles.insert(IdRole, "identifier");
    roles.insert(NameRole, "name");
    roles.insert(StateRole, "state");
    roles.insert(CountryRole, "country");
    roles.insert(CountryCodeRole, "countryCode");
    roles.insert(LongitudeRole, "longitude");
    roles.insert(LatitudeRole, "latitude");
    return roles;
}

void CitySearchModel::clear()
{
    if (!m_cities.isEmpty()) {
        beginRemoveRows(QModelIndex(), 0, m_cities.count() - 1);
        qDeleteAll(m_cities);
        m_cities.clear();
        endRemoveRows();
    }
}

CitySearchModel::Status CitySearchModel::handleFinished(const QByteArray &reply)
{
    QJsonDocument document = QJsonDocument::fromJson(reply);
    if (!document.isObject()) {
        return Error;
    }

    // Without a match there is no "results" in the reply
    const QJsonArray results = document.object().value(QLatin1String("results")).toArray();
    if (results.isEmpty()) {
        return Idle;
    }

    beginInsertRows(QModelIndex(), 0, results.count() - 1);
    foreach (const QJsonValue &value, results) {
        const QJsonObject cityJson = value.toObject();
        CityItem *city = new CityItem;
        city->id = QString::number(cityJson.value(QLatin1String("id")).toVariant().toLongLong());
        city->name = cityJson.value(QLatin1String("name")).toString();
        city->state = cityJson.value(QLatin1String("admin1")).toString();
        city->country = cityJson.value(QLatin1String("country")).toString();
        city->countryCode = cityJson.value(QLatin1String("country_code")).toString().toLower();
        city->lat = cityJson.value(QLatin1String("latitude")).toDouble();
        city->lon = cityJson.value(QLatin1String("longitude")).toDouble();
        m_cities.append(city);
    }
    endInsertRows();

    return Idle;
}

void CitySearchModel::request(const QString &name)
{
    if (m_reply) {
        m_reply->disconnect();
        m_reply->abort();
        m_reply->deleteLater();
        m_reply = nullptr;
    }

    clear();
    if (name.isEmpty()) {
        setStatus(Idle);
        return;
    }

    QUrlQuery query;
    query.addQueryItem(QLatin1String("name"), QString::fromLatin1(QUrl::toPercentEncoding(name)));
    query.addQueryItem(QLatin1String("count"), QLatin1String("20"));
    query.addQueryItem(QLatin1String("language"), QLocale().name().section(QLatin1Char('_'), 0, 0));

    QUrl url(QLatin1String("https://geocoding-api.open-meteo.com/v1/search"));
    url.setQuery(query);

    m_reply = network->get(QNetworkRequest(url));
    connect(m_reply, &QNetworkReply::finished, this, &CitySearchModel::slotFinished);
    setStatus(Loading);
}

CitySearchModel::Status CitySearchModel::status() const
{
    return m_status;
}

void CitySearchModel::setStatus(Status status)
{
    if (m_status != status) {
        m_status = status;
        emit statusChanged();
    }
}

void CitySearchModel::slotFinished()
{
    if (m_reply->error() != QNetworkReply::NoError) {
        setStatus(Error);
        m_reply->deleteLater();
        m_reply = 0;
        return;
    }

    setStatus(handleFinished(m_reply->readAll()));
    m_reply->deleteLater();
    m_reply = 0;
}
