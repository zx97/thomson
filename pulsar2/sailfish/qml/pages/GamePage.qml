// SPDX-FileCopyrightText: 2026 the Pulsar II port authors
// SPDX-License-Identifier: GPL-3.0-or-later

import QtQuick 2.0
import Sailfish.Silica 1.0
import Pulsar 1.0

Page {
    id: page
    allowedOrientations: Orientation.Landscape
    backgroundColor: "black"

    // The game core draws its own title, menu, HUD and playfield.
    GameItem {
        id: game
        anchors.fill: parent
    }

    // The side menu pauses the game (the timer stops) and holds the actions
    // that do not belong on the playfield.
    property bool menuOpen: false

    function openMenu() {
        menuOpen = true
        game.setPaused(true)
    }

    function closeMenu() {
        menuOpen = false
        game.setPaused(false)
    }

    // ---- start / menu choices ----------------------------------------------

    Row {
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: Theme.paddingLarge
        spacing: Theme.paddingLarge
        visible: game.state === 1
        Button {
            text: game.english ? "1 PLAYER" : "1 JOUEUR"
            onClicked: game.menuChoice(1)
        }
        Button {
            text: game.english ? "2 PLAYERS" : "2 JOUEURS"
            onClicked: game.menuChoice(2)
        }
        Button {
            text: game.english ? "TRAINING" : "ENTRAINEMENT"
            onClicked: game.menuChoice(3)
        }
    }

    // ---- name entry ---------------------------------------------------------

    Rectangle {
        id: namePanel
        z: 30
        visible: game.nameEntry
        anchors.centerIn: parent
        width: Math.min(page.width * 0.55, Theme.itemSizeHuge * 5)
        height: nameColumn.height + Theme.paddingLarge * 2
        color: "#ee000000"
        border.color: Theme.highlightColor
        border.width: 2
        radius: Theme.paddingSmall

        Column {
            id: nameColumn
            anchors.centerIn: parent
            width: parent.width - Theme.paddingLarge * 2
            spacing: Theme.paddingMedium
            Label {
                text: game.english ? "Your name" : "Votre nom"
                color: Theme.highlightColor
                anchors.horizontalCenter: parent.horizontalCenter
            }
            TextField {
                id: nameField
                width: parent.width
                maximumLength: 8
                inputMethodHints: Qt.ImhNoPredictiveText
                Keys.onReturnPressed: game.submitName(text)
            }
            Button {
                text: game.english ? "OK" : "VALIDER"
                anchors.horizontalCenter: parent.horizontalCenter
                onClicked: game.submitName(nameField.text)
            }
        }
    }

    // ---- side menu ----------------------------------------------------------

    Rectangle {
        id: menuPanel
        z: 10
        anchors.fill: parent
        visible: page.menuOpen
        color: "#dd000000"

        // A tap on the dark area resumes: the menu is a pause, and tapping
        // outside its buttons should feel like "go on".
        MouseArea {
            anchors.fill: parent
            onClicked: page.closeMenu()
        }

        Flickable {
            anchors.centerIn: parent
            width: Math.min(page.width * 0.52, Theme.itemSizeHuge * 6)
            height: Math.min(parent.height - Theme.paddingLarge * 2,
                             menuColumn.height)
            contentHeight: menuColumn.height
            clip: true

        Column {
            id: menuColumn
            width: parent.width
            spacing: Theme.paddingMedium

            Label {
                text: "PULSAR II"
                color: Theme.highlightColor
                font.pixelSize: Theme.fontSizeLarge
                anchors.horizontalCenter: parent.horizontalCenter
            }
            Label {
                text: game.code.length ? "CODE " + game.code : ""
                color: Theme.secondaryHighlightColor
                font.pixelSize: Theme.fontSizeExtraSmall
                anchors.horizontalCenter: parent.horizontalCenter
            }
            Button {
                // From the title, this is the way to the game menu where one
                // or two players are chosen.
                text: game.english ? "PLAY" : "JOUER"
                width: parent.width
                visible: game.state === 0
                onClicked: {
                    game.tapStart()
                    page.closeMenu()
                }
            }
            Button {
                text: game.english ? "RESUME" : "REPRENDRE"
                width: parent.width
                visible: game.state !== 0
                onClicked: page.closeMenu()
            }
            Button {
                text: game.english ? "ENTER A CODE" : "ENTRER UN CODE"
                width: parent.width
                onClicked: {
                    codeField.text = ""
                    codeError.text = ""
                    codePanel.visible = true
                    codeField.forceActiveFocus()
                }
            }
            Button {
                text: game.english ? "NEW LEVELS" : "NOUVEAUX NIVEAUX"
                width: parent.width
                visible: game.generatedSeries
                onClicked: {
                    game.newLevels()
                    page.closeMenu()
                }
            }
            Button {
                text: game.generatedSeries
                      ? (game.english ? "GENERATED LEVELS" : "NIVEAUX GENERES")
                      : (game.english ? "BACK TO ORIGINAL" : "REVENIR A L'ORIGINAL")
                width: parent.width
                visible: game.canSwitch
                onClicked: {
                    game.switchMode()
                    page.closeMenu()
                }
            }
            Button {
                text: game.portVersion
                      ? (game.english ? "VERSION: PORT" : "VERSION : PORT")
                      : (game.english ? "VERSION: ORIGINAL" : "VERSION : ORIGINE")
                width: parent.width
                visible: game.canSwitch
                onClicked: {
                    game.toggleVersion()
                    page.closeMenu()
                }
            }
            Button {
                text: game.english
                      ? "HAND: " + (game.leftHanded ? "LEFT" : "RIGHT")
                      : "MAIN : " + (game.leftHanded ? "GAUCHE" : "DROITE")
                width: parent.width
                onClicked: game.setLeftHanded(!game.leftHanded)
            }
            Button {
                text: game.english ? "LANGUAGE: EN" : "LANGUE : FR"
                width: parent.width
                onClicked: game.toggleLanguage()
            }
            Button {
                text: game.english
                      ? (game.muted ? "SOUND: OFF" : "SOUND: ON")
                      : (game.muted ? "SON : COUPE" : "SON : ACTIF")
                width: parent.width
                onClicked: game.muted = !game.muted
            }
            Button {
                text: game.english ? "HELP / CONTROLS" : "AIDE / COMMANDES"
                width: parent.width
                onClicked: helpPanel.visible = true
            }
            Button {
                text: game.english ? "QUIT" : "QUITTER"
                width: parent.width
                onClicked: Qt.quit()
            }
            Label {
                text: game.loadError
                visible: text.length > 0
                color: Theme.secondaryHighlightColor
                font.pixelSize: Theme.fontSizeExtraSmall
                width: parent.width
                wrapMode: Text.Wrap
            }
        }
        }
    }

    // ---- help (over everything) ---------------------------------------------

    Rectangle {
        id: helpPanel
        z: 40
        visible: false
        anchors.fill: parent
        color: "#f2000000"

        Column {
            anchors.centerIn: parent
            width: parent.width - Theme.paddingLarge * 4
            spacing: Theme.paddingSmall

            Label {
                text: game.english ? "CONTROLS" : "COMMANDES"
                color: Theme.highlightColor
                font.pixelSize: Theme.fontSizeLarge
                anchors.horizontalCenter: parent.horizontalCenter
            }
            Label {
                width: parent.width
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeSmall
                text: game.english
                      ? "Stick (left): fly; slide the finger for diagonals."
                      : "Disque (gauche) : piloter ; glissez le doigt pour les diagonales."
            }
            Label {
                width: parent.width
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeSmall
                text: game.english
                      ? "Fire disc: hold to fire; each new press drops a bomb."
                      : "Disque rouge : tirer en maintenant ; chaque nouvelle pression lance une bombe."
            }
            Label {
                width: parent.width
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeSmall
                text: game.english
                      ? "MENU: pause, series code, version, sound, quit."
                      : "MENU : pause, code de serie, version, son, quitter."
            }
            Label {
                width: parent.width
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeSmall
                text: game.english
                      ? "V: original version / port version."
                      : "V : version d'origine / version du port."
            }
            Label {
                width: parent.width
                wrapMode: Text.Wrap
                font.pixelSize: Theme.fontSizeSmall
                text: game.english
                      ? "Keyboard (if any): arrows or WASD, space, P, M, H."
                      : "Clavier (si present) : fleches ou WASD, espace, P, M, H."
            }
            Button {
                text: game.english ? "CLOSE" : "FERMER"
                anchors.horizontalCenter: parent.horizontalCenter
                onClicked: helpPanel.visible = false
            }
        }
    }

    // ---- code entry (over the paused game) ----------------------------------

    Rectangle {
        id: codePanel
        z: 20
        visible: false
        anchors.centerIn: parent
        width: Math.min(page.width * 0.55, Theme.itemSizeHuge * 5)
        height: codeColumn.height + Theme.paddingLarge * 2
        color: "#ee000000"
        border.color: Theme.highlightColor
        border.width: 2
        radius: Theme.paddingSmall

        Column {
            id: codeColumn
            anchors.centerIn: parent
            width: parent.width - Theme.paddingLarge * 2
            spacing: Theme.paddingMedium
            Label {
                text: game.english ? "SERIES CODE" : "CODE DE LA SERIE"
                color: Theme.highlightColor
                anchors.horizontalCenter: parent.horizontalCenter
            }
            TextField {
                id: codeField
                width: parent.width
                maximumLength: 9
                inputMethodHints: Qt.ImhNoPredictiveText
                Keys.onReturnPressed: {
                    if (game.applyCode(text)) {
                        codePanel.visible = false
                    } else {
                        codeError.text = game.english ? "INVALID CODE" : "CODE INVALIDE"
                    }
                }
            }
            Label {
                id: codeError
                text: ""
                color: "red"
                anchors.horizontalCenter: parent.horizontalCenter
            }
            Row {
                anchors.horizontalCenter: parent.horizontalCenter
                spacing: Theme.paddingLarge
                Button {
                    text: game.english ? "OK" : "VALIDER"
                    onClicked: {
                        if (game.applyCode(codeField.text)) {
                            codePanel.visible = false
                        } else {
                            codeError.text = game.english ? "INVALID CODE" : "CODE INVALIDE"
                        }
                    }
                }
                Button {
                    text: game.english ? "CANCEL" : "ANNULER"
                    onClicked: codePanel.visible = false
                }
            }
        }
    }

    Connections {
        target: game
        onStateChanged: {
            if (game.nameEntry) {
                nameField.forceActiveFocus()
            }
        }
        onMenuRequested: page.openMenu()
    }

    Component.onCompleted: {
        if (game.nameEntry) {
            nameField.forceActiveFocus()
        }
    }
}
