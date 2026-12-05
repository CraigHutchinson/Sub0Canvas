// Compile extension-1 data into qualified shell contributions. The viewer owns all rendering.
'use strict';

function compileCanvasExtensions(extensions) {
    const ids = new Set();
    const pages = new Map();
    const panels = [];
    const id = (value) => typeof value === 'string' && /^[a-z][a-z0-9-]{0,63}$/.test(value);
    const label = (value) => typeof value === 'string' && value.trim().length > 0 && value.length <= 160;
    const fields = (value, names) => value && typeof value === 'object'
        && Object.keys(value).length === names.length && names.every((name) => Object.hasOwn(value, name));
    const requireData = (condition, message) => { if (!condition) throw new Error('Canvas extension: ' + message); };

    requireData(Array.isArray(extensions), 'expected an array of extension-1 manifests.');
    for (const extension of extensions) {
        requireData(fields(extension, ['schema', 'id', 'views', 'pages', 'panels'])
            && extension.schema === 'extension-1' && id(extension.id)
            && [extension.views, extension.pages, extension.panels].every(Array.isArray), 'invalid extension-1 manifest.');
        requireData(!ids.has(extension.id), `duplicate extension "${extension.id}".`);
        ids.add(extension.id);
        const views = new Map();
        const panelIds = new Set();
        for (const view of extension.views) {
            requireData(fields(view, ['id', 'title', 'layer', 'renderer']) && id(view.id)
                && label(view.title) && label(view.layer) && label(view.renderer), `invalid view in "${extension.id}".`);
            requireData(!views.has(view.id), `duplicate view "${extension.id}/${view.id}".`);
            views.set(view.id, { id: view.id, title: view.title, layer: view.layer, renderer: view.renderer });
        }
        for (const page of extension.pages) {
            requireData(fields(page, ['id', 'title', 'views']) && id(page.id) && label(page.title)
                && Array.isArray(page.views) && page.views.length > 0
                && new Set(page.views).size === page.views.length && page.views.every((key) => views.has(key)),
                `invalid page or undefined view in "${extension.id}".`);
            const key = `${extension.id}/${page.id}`;
            requireData(!pages.has(key), `duplicate page "${key}".`);
            pages.set(key, { title: page.title, views: page.views.map((key) => views.get(key)) });
        }
        for (const panel of extension.panels) {
            requireData(fields(panel, ['id', 'title', 'slot', 'view']) && id(panel.id) && label(panel.title)
                && ['nav', 'inspector'].includes(panel.slot) && views.has(panel.view),
                `invalid panel or undefined view in "${extension.id}".`);
            requireData(!panelIds.has(panel.id), `duplicate panel "${extension.id}/${panel.id}".`);
            panelIds.add(panel.id);
            panels.push({ key: `${extension.id}/${panel.id}`, title: panel.title, slot: panel.slot, view: views.get(panel.view) });
        }
    }
    return { pages, panels };
}

const canvasExtensions = { compile: compileCanvasExtensions };
if (typeof module === 'object' && module.exports) module.exports = canvasExtensions;
else window.S0CanvasExtensions = canvasExtensions;
