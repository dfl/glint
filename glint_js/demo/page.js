// The same script runs in glint::js and in a browser.
const $ = (id) => document.getElementById(id);
const tracks = ['Kick', 'Snare', 'Hat', 'Break'];
const cells = tracks.map((name, t) => {
  const row = document.createElement('div');
  row.className = 'row';
  const label = document.createElement('span');
  label.className = 'name';
  label.textContent = name;
  row.appendChild(label);
  $('grid').appendChild(row);
  return Array.from({ length: 16 }, (_, s) => {
    const cell = document.createElement('div');
    cell.className = 'step';
    cell.classList.toggle('on', (s * (t + 1)) % 4 === 0);
    cell.addEventListener('pointerdown', () => cell.classList.toggle('on'));
    row.appendChild(cell);
    return cell;
  });
});
let playing = false, step = -1, next = 0, level = 0, bpm = 160;
function frame(now) {
  if (!playing) return;
  if (now >= next) {
    next = Math.max(next + 15000 / bpm, now);
    for (const row of cells) row[step]?.classList.remove('now');
    step = (step + 1) % 16;
    for (const row of cells) {
      row[step].classList.add('now');
      if (row[step].classList.contains('on')) level = 1;
    }
  }
  level *= 0.92;
  $('level').style.width = Math.round(level * 400) + 'px';
  requestAnimationFrame(frame);
}
function toggle() {
  playing = !playing;
  $('status').textContent = playing ? 'playing' : 'stopped';
  $('play').textContent = playing ? 'STOP' : 'PLAY';
  next = performance.now();
  if (playing) requestAnimationFrame(frame);
}
$('play').addEventListener('click', toggle);
$('tempo').addEventListener('input', () => { bpm = Number($('tempo').value); $('bpm').textContent = bpm; });
document.addEventListener('keydown', (e) => { if (e.code === 'Space') { e.preventDefault(); toggle(); } });
