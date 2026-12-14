import QtQuick
import QtCore
import QtQuick.Dialogs
import "Brand.js" as Brand

FolderDialog {
    id: picker
    objectName: "recordingFolderDialog"
    currentFolder: StandardPaths.writableLocation(StandardPaths.HomeLocation)
    title: qsTr("Choose a folder and start recording playback")
    acceptLabel: qsTr("Record here")

    // Qt's Basic fallback blends its selection into a light background
    // but defaults to white text. The popup inherits colors when it opens.
    // Restore the parent immediately, including when a native chooser opens.
    SystemPalette { id: colors }
    property bool useLightPalette: false

    function openForRecording() {
        useLightPalette = !!parentWindow && colors.light.hslLightness > 0.6
                          && colors.window.hslLightness > 0.6
        open()
        useLightPalette = false
        return visible
    }

    Binding {
        target: picker.parentWindow
        property: "palette.highlightedText"
        value: Brand.blue
        when: picker.useLightPalette
    }
    Binding {
        target: picker.parentWindow
        property: "palette.highlight"
        value: Brand.track
        when: picker.useLightPalette
    }
}
