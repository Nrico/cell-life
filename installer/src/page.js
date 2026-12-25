"use strict";
const $ = id => document.getElementById(id);
const el = (tag, props = {}, ...kids) => { const e = Object.assign(document.createElement(tag), props); e.append(...kids); return e; };
const APP = {
  name: "Cell Life", fetching: "Collecting a drop of water", writing: "Putting it on the slide", done: "The pond should appear in a few seconds.",
  progress(bar, pct) {                                // sixteen cells, the most the pond can hold
    if (!bar.firstChild) for (let i = 0; i < 16; i++) bar.append(el("i"));
    [...bar.children].forEach((c, i) => c.classList.toggle("on", pct >= (i + 1) * 6.25));
  },
};
const VIEWS = [["The pond", "dish.webp", "The pond on the first day. The bottom row counts each kind."], ["Inside an amoeba", "amoeba.webp", "Inside an amoeba. Its mitochondria light up when it burns sugar with oxygen."],
  ["Inside an alga", "alga.webp", "Inside an alga, with a tour that names each part and says what it does."], ["Infected", "phage.webp", "An infected amoeba in the middle of dividing. The white lollipops are new phages."],
  ["Population", "stats.png", "The population chart, with the latest births and deaths underneath."]];
function show(i) {
  const [, file, text] = VIEWS[i]; $("view").src = "clips/" + file; $("view").alt = text; $("caption").textContent = text;
  [...$("views").children].forEach((b, k) => { b.classList.toggle("on", k === i); b.setAttribute("aria-pressed", k === i); });
}
VIEWS.forEach(([name], i) => $("views").append(el("button", { type: "button", textContent: name, onclick: () => show(i) })));
show(0);

