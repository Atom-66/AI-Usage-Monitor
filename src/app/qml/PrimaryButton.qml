import QtQuick
import QtQuick.Controls

Button {
    id: control
    property var theme: ({})
    implicitHeight: 32
    font.pixelSize: 11

    background: Rectangle {
        radius: 5
        color: !control.enabled
               ? Qt.rgba(control.theme.muted ? control.theme.muted.r : 0.5,
                         control.theme.muted ? control.theme.muted.g : 0.5,
                         control.theme.muted ? control.theme.muted.b : 0.5, 0.28)
               : (control.hovered && control.theme.accent ? Qt.darker(control.theme.accent, 1.1) : (control.theme.accent || "#2f9e8f"))
    }
    contentItem: Text {
        text: control.text
        color: control.enabled ? "#ffffff" : (control.theme.muted || "#93a0b1")
        font.pixelSize: 11
        font.bold: true
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
    }
}
