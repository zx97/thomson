// SPDX-FileCopyrightText: 2026 the Pulsar II port authors
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick 2.0
import Sailfish.Silica 1.0
import "pages"
import "cover"

ApplicationWindow {
    id: app

    // The game is landscape-only: Silica/Lipstick handle the rotation, the
    // window manager and the back/close gesture.
    allowedOrientations: Orientation.Landscape

    initialPage: Component { GamePage { } }

    cover: Component {
        CoverPage { }
    }

    // Sailfish dims and blanks the screen on its own.  Ask the platform to
    // keep it lit while the game runs; if the module is missing, the game
    // still starts, only with the normal timeout.
    Component.onCompleted: {
        try {
            Qt.createQmlObject("import Nemo.KeepAlive 1.0; DisplayBlanking { preventBlanking: true }", app)
        } catch (error) {
            console.log("keepalive unavailable: " + error)
        }
    }
}
