// SPDX-FileCopyrightText: 2026 the Pulsar II port authors
// SPDX-License-Identifier: GPL-3.0-or-later

// QML plugin exposing GameItem to the Sailfish/QML frontend.

#include <QQmlExtensionPlugin>
#include <qqml.h>

#include "GameItem.h"

class Pulsar2Plugin : public QQmlExtensionPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID "org.qt-project.Qt.QQmlExtensionInterface")

public:
    void registerTypes(const char *uri) override
    {
        qmlRegisterType<GameItem>(uri, 1, 0, "GameItem");
    }
};

#include "plugin.moc"
