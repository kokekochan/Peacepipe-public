.pragma library

// Single source for the native app, quick panel and icon asset checks.
var blue = "#003153"
// Light details on dark surfaces keep tracks and thin lines visible.
var track = "#a4c6de"

// The only status exceptions to the blue accent. White labels exceed 4.5:1.
var onGreen = "#09733C"
var offRed = "#C21E32"

function tint(color, opacity) {
    return Qt.rgba(color.r, color.g, color.b, opacity)
}
