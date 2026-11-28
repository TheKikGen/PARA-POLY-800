# SPDX-License-Identifier: GPL-3.0-or-later
# Builds the single-file panel: ui/panel.html with the factory banks, the build variant and the DSEG font inlined.
#   cmake -DPANEL=<panel.html> -DPRESETS=<presets_native.js> -DFONT=<font.woff2> -DPURE=<true|false> -DOUT=<ui.html> -P make_ui.cmake
file(READ "${PANEL}" html)
file(READ "${PRESETS}" presets)
file(READ "${FONT}" font HEX)
set(tag "<script src=\"presets_native.js\"></script><script src=\"variant.js\"></script>")
string(FIND "${html}" "${tag}" at)
if(at LESS 0)
    message(FATAL_ERROR "make_ui: script tags not found in ${PANEL}")
endif()
string(REPLACE "${tag}" "<script>\n${presets}\n</script><script>const PURE=${PURE};</script>" html "${html}")
# the font as bytes in a hex string, registered through the FontFace API (works from a file URL and NavigateToString)
string(REGEX REPLACE "@font-face \\{[^}]*\\}" "" html "${html}")
set(fontjs "<script>(function(){const h='${font}';const b=new Uint8Array(h.length/2);for(let i=0;i<b.length;i++)b[i]=parseInt(h.substr(2*i,2),16);
const f=new FontFace('DSEG14',b.buffer);document.fonts.add(f);f.load().then(()=>{if(typeof paintP==='function')paintP()})})();</script>\n</head>")
string(REPLACE "</head>" "${fontjs}" html "${html}")
file(WRITE "${OUT}" "${html}")
