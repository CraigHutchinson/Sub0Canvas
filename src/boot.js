// What index.html opens, from its address: a bundle, the event provider, a local repository, or files the person picks. A file of its own, so
// the page runs under a policy that allows no inline script.
const canvasParams = new URLSearchParams(window.location.search);
const eventMode = canvasParams.get('live') === '1' ? 'live' : canvasParams.get('archive') === '1' ? 'archive' : '';
function openCanvas(extensions) {
  window.S0View = window.S0CanvasViewer.mount(document.body, {
    demo: window.SUB0CANVAS_DEMO,
    route: window.S0CanvasViewer.browserRoute(window),
    bundle: canvasParams.get('bundle'),
    fetch: window.S0Session.fetch,
    provider: eventMode ? window.S0CanvasProviders.createHttpProvider('/rpc', { schema: 'canvas-event-provider-1', members: { source: eventMode }, fetch: window.S0Session.fetch }) : undefined,
    activity: Boolean(eventMode),
    providerPollMs: eventMode === 'archive' ? 0 : undefined,
    extensions,
  });
}

// `?repo=NAME[&rev=REV][&backend=libgit2]` reads a local repository through the server, on demand. `prefetch`, `trace` and `replay` are for the walk benchmark.
function openRepository(repo) {
  const flag = (name) => canvasParams.get(name) === '1';
  const metrics = [];
  const browse = window.S0CanvasProviders.createBrowseProvider({
    repo, rev: canvasParams.get('rev') || 'HEAD', backend: canvasParams.get('backend') || 'cli', fetch: window.S0Session.fetch,
    onExchange: flag('trace') ? (metric) => metrics.push(metric) : undefined,
  });
  const source = flag('replay') || flag('prefetch')
    ? window.S0CanvasProviders.createWalkProvider(browse, { capture: flag('replay'), prefetch: flag('prefetch') }) : browse;
  const mount = () => window.S0CanvasViewer.mount(document.body, { repository: source, route: window.S0CanvasViewer.browserRoute(window) });
  window.S0View = mount();
  window.addEventListener('pagehide', () => browse.close());
  // The address names the commit that was opened, so a copied link stays on it.
  browse.open().then(({ revisionId, at }) => {
    canvasParams.set('rev', at?.worktree ? 'worktree' : revisionId);
    window.history.replaceState(null, '', '?' + canvasParams + window.location.hash);
  }, () => {});
  window.S0View.settled()
    .then(() => new Promise((resolve) => requestAnimationFrame(() => setTimeout(resolve, 0))))
    .then(() => {
      if (flag('trace')) metrics.push({ kind: 'rootPaint', elapsedMs: performance.now(), bytes: 0 });
      document.body.dataset.opened = '1';
    });
  window.S0Walk = {
    metrics,
    stats: async () => (await browse.info()).stats,
    close: () => browse.close(),
    async replay() {
      source.replay();
      window.S0View.destroy();
      window.history.replaceState(null, '', window.location.pathname + window.location.search);
      window.S0View = mount();
      await window.S0View.settled();
    },
  };
}

if (canvasParams.has('repo')) {
  openRepository(canvasParams.get('repo'));
} else if (!eventMode && !canvasParams.has('bundle') && canvasParams.get('extension') === 'fixture') {
  fetch('fixtures/front-door/extension.json')
    .then((response) => {
      if (!response.ok) throw new Error('HTTP ' + response.status);
      return response.json();
    })
    .then((fixture) => {
      openCanvas([fixture]);
      if (!window.S0View.state.doc) window.S0View.load(window.SUB0CANVAS_DEMO, 'demo');
    })
    .catch((error) => {
      openCanvas();
      const problems = document.getElementById('problems');
      problems.textContent = 'Could not load the extension fixture. Serve this page with npm run serve. ' + error.message;
      problems.hidden = false;
    });
} else {
  openCanvas();
}
