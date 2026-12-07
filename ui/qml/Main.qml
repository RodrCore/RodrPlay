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

        // Indicador de estado (Etapa 3): bit-perfect o no, y por que.
        ColumnLayout {
            Layout.fillWidth: true
            visible: playerViewModel.qualityHeadline.length > 0
            spacing: 2

            Label {
                text: playerViewModel.qualityHeadline
                font.bold: true
                color: playerViewModel.bitPerfect ? "#2e7d32" : "#b26a00"
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                font.pixelSize: 12
                opacity: 0.8
                text: playerViewModel.qualityDetail
            }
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

        // Volumen de la app: en bit-perfect no actua (manda el sistema/DAC),
        // asi que se muestra atenuado con el aviso, no oculto.
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 2

            RowLayout {
                Layout.fillWidth: true
                Label { text: "Volumen" }
                Slider {
                    Layout.fillWidth: true
                    from: 0
                    to: 1
                    enabled: playerViewModel.volumeEnabled
                    value: playerViewModel.volume
                    onMoved: playerViewModel.volume = value
                }
            }
            Label {
                Layout.fillWidth: true
                visible: playerViewModel.volumeHint.length > 0
                wrapMode: Text.WordWrap
                font.pixelSize: 12
                opacity: 0.8
                text: playerViewModel.volumeHint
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
