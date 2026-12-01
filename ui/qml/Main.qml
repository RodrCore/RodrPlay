import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ApplicationWindow {
    visible: true
    width: 360
    height: 640
    title: "RodrPlay"

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 16
        spacing: 12

        Label {
            Layout.fillWidth: true
            elide: Text.ElideMiddle
            font.pixelSize: 18
            text: playerViewModel.currentFile.length > 0 ? playerViewModel.currentFile : "Ningun archivo"
        }

        Slider {
            id: seekSlider
            Layout.fillWidth: true
            from: 0
            to: 1
            value: playerViewModel.durationSeconds > 0
                   ? playerViewModel.positionSeconds / playerViewModel.durationSeconds
                   : 0
            onMoved: playerViewModel.seekToFraction(value)
        }

        Label {
            text: Math.floor(playerViewModel.positionSeconds) + " / " + Math.floor(playerViewModel.durationSeconds) + " s"
        }

        RowLayout {
            spacing: 12

            Button {
                text: playerViewModel.isPlaying ? "Pausar" : "Reproducir"
                onClicked: playerViewModel.togglePlayPause()
            }
            Button {
                text: "Siguiente"
                onClicked: playerViewModel.next()
            }
            Button {
                text: "Actualizar lista"
                onClicked: playerViewModel.refreshFiles()
            }
        }

        ListView {
            Layout.fillWidth: true
            Layout.fillHeight: true
            model: playerViewModel.files
            delegate: ItemDelegate {
                width: ListView.view.width
                text: modelData
                onClicked: playerViewModel.playFile(modelData)
            }
        }
    }
}
