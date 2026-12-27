// Every entry and release URL is in the HTML. Filtering is optional.
const filters = document.getElementById('filters')
const rows = [...document.querySelectorAll('li[data-os]')]
const buttons = [...filters.querySelectorAll('button')]
const other = document.getElementById('language')
const alternate = other.getAttribute('href')
const download = document.getElementById('download')
function showReleases() {
  const hash = location.hash.slice(1)
  const selected = buttons.find(b => b.dataset.platform === hash)?.dataset.platform || 'all'
  for (const b of buttons) b.setAttribute('aria-pressed', b.dataset.platform === selected)
  for (const row of rows) row.hidden = selected !== 'all' && row.dataset.os !== selected
  const entry = rows.find(r => r.id === hash)
  const details = entry?.querySelector('details')
  if (details) details.open = true
  other.href = alternate + (selected !== 'all' || entry ? location.hash : '')
  download.href = '/#' + (selected === 'all' ? entry?.dataset.os || 'download' : selected)
}
for (const b of buttons) b.onclick = () => {
  const key = b.dataset.platform
  const hash = key === 'all' ? '' : '#' + key
  if (location.hash !== hash) history.pushState(null, '', location.pathname + location.search + hash)
  showReleases()
}
other.addEventListener('click', e => {
  if (!(e.ctrlKey || e.metaKey || e.shiftKey || e.altKey)) {
    try { localStorage.setItem('errasynth.lang', other.lang === 'en' ? 'en' : 'zh') } catch {}
  }
})
window.addEventListener('hashchange', showReleases)
window.addEventListener('pageshow', showReleases)
filters.hidden = false
showReleases()
