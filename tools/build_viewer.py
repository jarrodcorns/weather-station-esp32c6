#!/usr/bin/env python3
"""Build the single-file offline viewer: inlines web/app.css + web/app.js + viewer.js into one HTML.
Outputs offline-viewer/weather-viewer.html (double-click on any PC) and web/viewer.htm (served by the station)."""
import os
root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
rd = lambda *p: open(os.path.join(root, *p), encoding='utf-8').read()
html = rd('offline-viewer', 'src', 'viewer.html')
js_safe = lambda s: s.replace('</script', '<\\/script')
html = html.replace('/*__CSS__*/', rd('web', 'app.css')).replace('/*__APPJS__*/', js_safe(rd('web', 'app.js'))).replace('/*__VIEWERJS__*/', js_safe(rd('offline-viewer', 'src', 'viewer.js')))
for out in (os.path.join(root, 'offline-viewer', 'weather-viewer.html'), os.path.join(root, 'web', 'viewer.htm')):
    open(out, 'w', encoding='utf-8').write(html)
print('build_viewer: %d bytes -> offline-viewer/weather-viewer.html + web/viewer.htm' % len(html))
