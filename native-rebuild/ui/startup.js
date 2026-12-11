// Prepare the first page while the native parent remains hidden. Carousel
// changes made after startup keep their normal entrance animation.
export async function prepareInitialView(root,{remoteTimeoutMs=800}={}) {
  const document = root.ownerDocument;
  const view = document.defaultView;
  const previews = [...root.querySelectorAll(".preview.current")];
  const remote = /^https?:/i;
  const decode=image=>{
    const source=image.currentSrc||image.src||'';
    // A source that cannot be loaded must not abort startup: the manager would
    // stay hidden until the native deadline and then show its init-timeout
    // surface. This is reachable for any remote cover, including a configured
    // repository and a remembered loopback asset URL whose port is stale.
    if(!remote.test(source))return image.decode().catch(()=>{});
    // An unavailable remote cover must not keep the entire manager hidden.
    // The visible page owns retries and can finish the image after first show.
    let timer;
    return Promise.race([image.decode().catch(()=>{}),new Promise(resolve=>{
      timer=setTimeout(resolve,remoteTimeoutMs);
    })]).finally(()=>clearTimeout(timer));
  };
  const pending = [...root.querySelectorAll("img")].map(decode);
  const sources = new Set();
  for (const preview of previews) {
    const value = view.getComputedStyle(preview).getPropertyValue("--image").trim();
    const match = /^url\((?:"([^"]*)"|'([^']*)'|([^)]*))\)$/.exec(value);
    const source = match && (match[1] ?? match[2] ?? match[3]).trim();
    if (source && !sources.has(source)) {
      sources.add(source);
      const image = new view.Image();
      image.src = source;
      pending.push(decode(image));
    }
    for (const animation of preview.getAnimations()) animation.finish();
    preview.style.animation = "none";
  }
  // The native window stays hidden until this resolves, so frames may be
  // throttled during startup. A short fallback still lets the ready command
  // through instead of parking the manager on the init-timeout surface.
  const nextFrame=()=>new Promise(resolve=>{
    let settled=false,timer;
    const finish=()=>{if(settled)return;settled=true;clearTimeout(timer);resolve();};
    view.requestAnimationFrame(finish);
    timer=setTimeout(finish,50);
  });
  const fontsReady=Promise.race([document.fonts.ready,new Promise(resolve=>setTimeout(resolve,remoteTimeoutMs))]);
  await Promise.all([fontsReady, ...pending]);
  // Let the decoded image and final styles reach the renderer before the
  // trusted native ready command permits the top-level window to be shown.
  await nextFrame();
  await nextFrame();
}
