// The Setlists page: each part has a preset and a scene (the blocks of that preset that are on), on a small stand-in for the page.
import assert from 'node:assert/strict';
class Element {
  constructor(tag) { this.tag = tag; this.children = []; this.attributes = {}; this.dataset = {}; this.textContent = ''; this.className = ''; }
  append(...nodes) { this.children.push(...nodes); }
  replaceChildren(...nodes) { this.children = nodes; }
  setAttribute(name, value) { this.attributes[name] = String(value); }
  all(test) { return this.children.flatMap(c => c instanceof Element ? [...(test(c) ? [c] : []), ...c.all(test)] : []); }
}
const saved = new Map();
globalThis.document = { createElement: tag => new Element(tag) };
globalThis.localStorage = { getItem: k => saved.get(k) ?? null, setItem: (k, v) => saved.set(k, v), removeItem: k => saved.delete(k) };
const { SetlistView } = await import('../../web/setlist_view.js');
// Blocks in chain order; their slots differ from their places, and the scene's bits go by slot.
const chains = { 0: [{ slot: 4, name: 'DRIVE', on: true }, { slot: 0, name: 'CHORUS', on: false }, { slot: 8, name: 'CAB', on: true }], 1: [{ slot: 2, name: 'ECHO', on: true }] };
const root = new Element('div'), errors = [], view = new SetlistView(root, { blocks: p => chains[p], error: e => errors.push(e) });
await view.attach(null, { 0: { name: 'ONE' }, 1: { name: 'TWO' } });
const click = text => root.all(e => e.tag === 'button' && e.textContent === text)[0].onclick();
const labelled = label => root.all(e => e.attributes['aria-label'] === label)[0];
const choose = (label, value) => { const e = labelled(label); e.value = value; e.onchange(); };
const blocks = n => root.all(e => e.className === 'setlist-scene')[n - 1].children.slice(1);
const shown = n => blocks(n).map(b => [b.textContent, b.attributes['aria-pressed'], b.disabled]);
const parts = () => view.data.songs[0].parts;

click('New song');
assert.equal(labelled('Scene for part 1').value, 'saved'); assert.equal('scene' in parts()[0], false);
assert.deepEqual(shown(1), [['DRIVE', 'true', true], ['CHORUS', 'false', true], ['CAB', 'true', true]]);   // as saved: shown, not editable
choose('Scene for part 1', 'own');
assert.equal(parts()[0].scene, 1 << 4 | 1 << 8);                                                          // starts from the saved states
blocks(1)[0].onclick(); blocks(1)[1].onclick();
assert.equal(parts()[0].scene, 1 << 0 | 1 << 8); assert.deepEqual(shown(1), [['DRIVE', 'false', false], ['CHORUS', 'true', false], ['CAB', 'true', false]]);
assert.equal(JSON.parse(saved.get('frost-setlist-draft')).songs[0].parts[0].scene, 1 << 0 | 1 << 8);       // the draft keeps it

click('Add part');                                                                                        // copies the preset and the scene, and is its own part
assert.deepEqual(parts()[1], { name: 'Part 2', preset: 0, scene: 1 << 0 | 1 << 8 });
blocks(2)[2].onclick(); assert.equal(parts()[1].scene, 1); assert.equal(parts()[0].scene, 1 << 0 | 1 << 8);
choose('Preset for part 2', '1');                                                                         // another preset: other blocks, so as saved again
assert.equal(parts()[1].preset, 1); assert.equal('scene' in parts()[1], false); assert.deepEqual(shown(2), [['ECHO', 'true', true]]);
choose('Scene for part 1', 'saved'); assert.equal('scene' in parts()[0], false);

choose('Preset for part 2', '9');                                                                         // a missing preset has no blocks to choose
assert.equal(labelled('Scene for part 2').disabled, true); assert.deepEqual(shown(2), []);
assert.deepEqual(errors, []);
console.log('setlist page scene checks passed');
