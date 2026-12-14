.pragma library

var types = ["limiter", "compressor", "expander", "gate", "deesser",
             "noiseSuppression", "channel", "stereo", "convolution"]

function name(type) {
    if (type === "eq") return qsTr("Equalizer")
    if (type === "limiter") return qsTr("Limiter")
    if (type === "compressor") return qsTr("Compressor")
    if (type === "expander") return qsTr("Expander")
    if (type === "gate") return qsTr("Gate")
    if (type === "deesser") return qsTr("De-esser")
    if (type === "noiseSuppression") return qsTr("Noise suppression")
    if (type === "channel") return qsTr("Channel matrix")
    if (type === "stereo") return qsTr("Stereo tools")
    if (type === "convolution") return qsTr("Convolution")
    return type
}
function paramLabel(key) {
    switch (key) {
    case "thresholdDb": return qsTr("Threshold")
    case "ratio": return qsTr("Ratio")
    case "attackMs": return qsTr("Attack")
    case "releaseMs": return qsTr("Release")
    case "kneeDb": return qsTr("Knee")
    case "makeupDb": return qsTr("Makeup gain")
    case "mix": return qsTr("Mix")
    case "detectionHz": return qsTr("Detection Hz")
    case "ceilingDb": return qsTr("Ceiling")
    case "lookaheadMs": return qsTr("Lookahead")
    case "width": return qsTr("Stereo width")
    case "crossfeed": return qsTr("Crossfeed")
    case "crossfeedDelayMs": return qsTr("Crossfeed delay")
    case "bassDb": return qsTr("Bass")
    case "trebleDb": return qsTr("Treble")
    case "loudnessDb": return qsTr("Loudness")
    case "balance": return qsTr("Balance")
    case "gainsDb": return qsTr("Channel gains")
    case "delayMs": return qsTr("Channel delays")
    case "invert": return qsTr("Invert channels")
    case "matrix": return qsTr("Matrix")
    case "reductionDb": return qsTr("Reduction")
    case "wet": return qsTr("Wet")
    default: return key
    }
}
function parameters(type) {
    if (type === "limiter")
        return [{key:"ceilingDb",min:-24,max:0,step:0.1,def:-1},
                {key:"attackMs",min:0.1,max:20,step:0.1,def:1},
                {key:"releaseMs",min:10,max:1000,step:5,def:100},
                {key:"lookaheadMs",min:0,max:20,step:0.5,def:5}]
    if (type === "noiseSuppression")
        return [{key:"reductionDb",min:0,max:60,step:0.5,def:24},
                {key:"thresholdDb",min:-100,max:0,step:0.5,def:-50},
                {key:"attackMs",min:0.1,max:100,step:0.1,def:5},
                {key:"releaseMs",min:5,max:2000,step:5,def:100}]
    if (type === "compressor" || type === "expander" || type === "gate"
            || type === "deesser")
        return [{key:"thresholdDb",min:-80,max:0,step:0.5,def:-18},
                {key:"ratio",min:1,max:30,step:0.1,def:4},
                {key:"attackMs",min:0.1,max:100,step:0.1,def:10},
                {key:"releaseMs",min:5,max:2000,step:5,def:120},
                {key:"kneeDb",min:0,max:24,step:0.5,def:6},
                {key:"makeupDb",min:-12,max:24,step:0.5,def:0},
                {key:"mix",min:0,max:1,step:0.01,def:1}]
            .concat(type === "deesser" ? [{key:"detectionHz",min:20,max:20000,step:10,def:6000}] : [])
    if (type === "stereo")
        return [{key:"width",min:0,max:2,step:0.01,def:1},
                {key:"crossfeed",min:0,max:1,step:0.01,def:0},
                {key:"crossfeedDelayMs",min:0,max:5,step:0.05,def:0.35},
                {key:"bassDb",min:-12,max:12,step:0.5,def:0},
                {key:"trebleDb",min:-12,max:12,step:0.5,def:0},
                {key:"loudnessDb",min:0,max:24,step:0.5,def:0},
                {key:"balance",min:-1,max:1,step:0.01,def:0}]
    if (type === "channel")
        return [{key:"balance",min:-1,max:1,step:0.01,def:0}]
    return []
}
