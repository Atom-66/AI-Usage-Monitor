import QtQuick
import org.kde.plasma.configuration

ConfigModel {
    ConfigCategory {
        name: (Qt.locale().name.toLowerCase().indexOf("pl") >= 0) ? "Ogólne" : "General"
        icon: "preferences-system"
        source: "configGeneral.qml"
    }
}
