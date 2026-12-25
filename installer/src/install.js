// Works on the ESP8266 family. Boards with more than 1 MB of storage run the same program.
const CHIP = "ESP8266", FLASH = ["1MB", "2MB", "4MB", "8MB", "16MB"], APP_AT = 0;
// USB chips found on D1 mini boards and their copies: CH340, CP210x, FTDI
const USB = [0x1a86, 0x10c4, 0x0403].map(usbVendorId => ({ usbVendorId }));
// The page defines APP = { name, fetching, writing, done, progress(pct) } before this runs.

// ---- status -------------------------------------------------------------------
function say(head, text = "", buttons = []) {
  $("head").textContent = head; $("text").textContent = text;
  $("act").replaceChildren(...buttons.map(([label, f, quiet]) => el("button", { type: "button", onclick: f, className: quiet ? "quiet" : "", textContent: label })));
}
function progress(pct) {
  let bar = $("bar");
  if (!bar) {
    bar = el("div", { id: "bar" }); bar.setAttribute("role", "progressbar"); bar.setAttribute("aria-label", "Install progress");
    $("act").replaceChildren(bar);
  }
  bar.setAttribute("aria-valuenow", pct); APP.progress(bar, pct);
}
const installButton = (label = "Install") => [label, install];
let busy = false;
function idle() {
  if (!navigator.serial) return say("Open this page in Chrome or Edge on a computer", "This browser can’t talk to USB boards. Safari, Firefox and phones don’t support it.");
  say("Plug in the board", "Use a USB cable that carries data, then press Install.", [installButton()]);
}

// ---- installing ---------------------------------------------------------------
class Stop extends Error { constructor(head, text) { super(head); this.head = head; this.text = text; } }

// The firmware is one download, checked before anything is written.
async function fetchParts() {
  let all;
  try {
    const r = await fetch("firmware.bin.gz"); if (!r.ok) throw new Error(r.status);
    all = await new Response(r.body.pipeThrough(new DecompressionStream("gzip"))).arrayBuffer();
    const sum = [...new Uint8Array(await crypto.subtle.digest("SHA-256", all))].map(b => b.toString(16).padStart(2, "0")).join("");
    if (sum !== DATA.blob) throw new Error("wrong checksum");
  } catch (e) { console.error("download", e); throw new Stop("The download didn’t work", "Nothing was changed. Check your internet connection and reload this page."); }
  let at = 0;
  return DATA.parts.map(([address, size]) => ({ address, data: new Uint8Array(all.slice(at, at += size)) }));
}

// What is on the board now: "same", "older", "blank" or "other".
async function whatsThere(loader) {
  for (const [size, md5] of [[DATA.size, DATA.md5], ...DATA.older])
    if (await loader.flashMd5sum(APP_AT, size) === md5) return md5 === DATA.md5 ? "same" : "older";
  return (await loader.readFlash(APP_AT, 16)).every(b => b === 0xff) ? "blank" : "other";
}
const ask = (head, text, yes, no) => new Promise(done => say(head, text, [[yes, () => done(true)], [no, () => done(false), true]]));

async function install() {
  if (busy) return;
  let port;
  try { port = await navigator.serial.requestPort({ filters: USB }); }
  catch (e) {
    if (e.name === "NotFoundError") return say("No board chosen", "Press Install and pick “USB Serial” in the list. If the list is empty, see “If the board isn’t found” below.", [installButton()]);
    return say("The browser wouldn’t open the board list", e.message, [installButton("Try again")]);
  }
  busy = true;
  const transport = new esptool.Transport(port, false);
  let stage = "connect", loader, end;
  const log = [];
  try {
    say("Connecting to the board", "Keep it plugged in.");
    loader = new esptool.ESPLoader({ transport, baudrate: 115200, romBaudrate: 115200, terminal: { clean() {}, writeLine: s => log.push(s), write: s => log.push(s) } });
    await loader.main();
    stage = "check";
    if (loader.chip.CHIP_NAME !== CHIP) throw new Stop("This isn’t a D1 mini", `The board has an ${loader.chip.CHIP_NAME} chip and this needs an ${CHIP} or ESP8285. Nothing was changed.`);
    const size = await loader.detectFlashSize();
    if (!FLASH.includes(size)) throw new Stop("This board won’t work", `It has the right chip but ${size || "an unknown amount"} of storage, and this needs at least 1 MB. Nothing was changed.`);
    say("Checking what’s on the board");
    const now = await whatsThere(loader);
    let go = true;
    if (now === "same") go = await ask(`This board already has ${APP.name}`, "It’s the same version. Installing again is safe.", "Install again", "Leave it");
    else if (now === "other") go = await ask("There’s something else on this board", "It could be another project, or an install that didn’t finish. Installing replaces it, and this page can’t bring it back.", "Replace it", "Leave it");
    if (!go) end = () => say("Nothing was changed", "The board is running what it had before.", [installButton()]);
    else {
      say(APP.fetching, "The download is a quarter of a megabyte.");
      const fileArray = await fetchParts();
      stage = "write";
      say(now === "older" ? `Updating ${APP.name}` : APP.writing, "This takes under a minute. Don’t unplug the board or close this page."); progress(0);
      const sizes = fileArray.map(f => f.data.length), all = sizes.reduce((a, b) => a + b);
      // Every part is read back as a checksum by the board; a mismatch throws.
      await loader.writeFlash({ fileArray, flashMode: "keep", flashFreq: "keep", flashSize: "keep", eraseAll: false, compress: true,
        reportProgress: (i, done, total) => progress(Math.floor(100 * (sizes.slice(0, i).reduce((a, b) => a + b, 0) + sizes[i] * done / total) / all)) });
      stage = "done";
      end = () => { say("Now look at the board", APP.done, [installButton("Install on another board")]); if (APP.cheer) APP.cheer(); };
    }
  } catch (e) {
    console.error(stage, e, log.join("\n"));
    end = () => {
      const again = [installButton("Try again")];
      if (e instanceof Stop) say(e.head, e.text, again);
      else if (stage === "write") say("The install didn’t finish", "The board won’t start until it does. Check the cable, then press Try again.", again);
      else if (stage === "connect" && /open/i.test(e.message)) say("Another program is using the board", "Close any serial monitor or other tab that is connected to it, then try again.", again);
      else say("The board didn’t answer", "Nothing was changed. Unplug it, plug it back in and try again. If the screen shield is on, make sure every pin is seated.", again);
    };
  }
  if (loader && loader.chip) try { await loader.after("hard_reset"); } catch (e) { console.warn("reset", e); }
  try { await transport.disconnect(); } catch (e) { console.warn("close", e); }
  busy = false;
  end();
}
addEventListener("beforeunload", e => { if (busy) e.preventDefault(); });

idle();
