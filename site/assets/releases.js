// The archive, per-version details, file links and thumbnails are all static.
const filters = document.getElementById('filters')
const rows = [...document.querySelectorAll('li[data-os]')]
const buttons = [...filters.querySelectorAll('button')]
const other = document.getElementById('language')
const alternate = other.getAttribute('href')
const download = document.getElementById('download')
const early = document.getElementById('early')
const timeline = document.getElementById('timeline')
const groups = [...timeline.querySelectorAll('.period')]
const platformWork = document.getElementById('platform-work')
const changes = [...platformWork.querySelectorAll('[data-work]')]
const home = download.pathname
const milestones = [...timeline.querySelectorAll('article')]
const shots = early.querySelector('.shot-nav')
const search = document.getElementById('search')
const nothing = document.getElementById('nothing')
const index = new Map([...rows, ...milestones, ...changes].map(node => [
  node, (node.id + ' ' + node.textContent + ' ' +
         (node.querySelector('.sha')?.getAttribute('href') || '')).toLowerCase()
]))
let expanded = null
function setLinks(hash, platform) {
  other.href = alternate + hash
  download.href = home + '#' + (platform || 'download')
}

function refresh() {
  const query = search.value.trim().toLowerCase()
  const version = query.match(/^v?([0-9]+[.][0-9]+[.][0-9]+)$/)
  const matches = node => {
    if (!version) return index.get(node).includes(query)
    // An exact version should find its own row and platform variants, not a prefix (1 vs 10).
    if (node.dataset.os) return node.id.split('-')[0] === 'v' + version[1]
    return index.get(node).split(/[^0-9.]+/).includes(version[1])
  }
  const hash = location.hash.slice(1)
  const change = changes.find(item => item.id === hash)
  const track = change?.dataset.work
  const selected = buttons.find(b => b.dataset.platform === hash)?.dataset.platform ||
                   (track && track !== 'shared' ? track : 'all')
  const all = selected === 'all'
  const entry = rows.find(r => r.id === hash)
  for (const b of buttons) b.setAttribute('aria-pressed', b.dataset.platform === selected)
  // Restore the reader's own open sections when they finish a search.
  if (query && !expanded) expanded = new Set(document.querySelectorAll('details[open]'))
  if (!query && expanded) {
    for (const d of document.querySelectorAll('details')) d.open = expanded.has(d)
    expanded = null
  }
  for (const row of rows) {
    row.hidden = (!all && row.dataset.os !== selected) || !matches(row)
    if (query && !row.hidden) {
      const summary = [row.id, row.querySelector('h2').textContent, row.querySelector('p').textContent]
      const details = row.querySelector('.note')
      details.open = expanded.has(details) || !summary.join(' ').toLowerCase().includes(query)
      const files = row.querySelector('.files')
      files.open = expanded.has(files) || (query.length > 3 && files.textContent.toLowerCase().includes(query))
    }
  }
  for (const m of milestones) m.hidden = !matches(m)
  for (const group of groups) {
    group.hidden = !group.querySelector('article:not([hidden])')
    if (query) group.open = !group.hidden
  }
  shots.hidden = !!query
  early.hidden = !all || !early.querySelector('.period:not([hidden])')
  timeline.hidden = !all || groups.every(g => g.hidden)
  for (const item of changes) {
    const key = item.dataset.work
    const onPlatform = all || key === selected || (key === 'shared' && selected !== 'windows')
    item.hidden = !onPlatform || !matches(item)
  }
  platformWork.hidden = changes.every(item => item.hidden)
  if (query || !all || change || hash === platformWork.id) platformWork.open = !platformWork.hidden
  nothing.hidden = !platformWork.hidden || !timeline.hidden || rows.some(r => !r.hidden)
  const recognized = entry || !all || change || hash === platformWork.id || timeline.contains(document.getElementById(hash))
  setLinks(recognized ? location.hash : '', all ? entry?.dataset.os : selected)
}

function navigate() {
  search.value = ''
  refresh()
  const target = document.getElementById(location.hash.slice(1))
  if (!target) return
  if (target.classList.contains('scope')) {
    document.querySelector('.tools').scrollIntoView({block: 'nearest'})
    return
  }
  const note = target.querySelector('.note')
  const group = target.closest('.period')
  if (note) note.open = true
  if (group) group.open = true
  if (target === platformWork) platformWork.open = true
  if (note || group || target === early) target.scrollIntoView({block: 'start'})
}

for (const b of buttons) b.addEventListener('click', () => {
  const key = b.dataset.platform
  const hash = key === 'all' ? '' : '#' + key
  if (location.hash !== hash) history.pushState(null, '', location.pathname + location.search + hash)
  refresh()
})
search.addEventListener('input', refresh)
document.getElementById('clear').addEventListener('click', () => {
  search.value = ''
  refresh()
  search.focus()
})
for (const link of document.querySelectorAll('.masthead nav a, .shot-nav a, .perma')) {
  link.addEventListener('click', e => {
    if (e.ctrlKey || e.metaKey || e.shiftKey || e.altKey) return
    if (location.hash === link.hash) navigate()
  })
}
for (const row of rows) {
  const details = row.querySelector('.note')
  details.querySelector('summary').addEventListener('click', () => {
    if (location.hash && !rows.some(r => '#' + r.id === location.hash)) return
    setLinks(details.open ? '' : '#' + row.id, details.open ? null : row.dataset.os)
  })
}
other.addEventListener('click', e => {
  if (!(e.ctrlKey || e.metaKey || e.shiftKey || e.altKey)) {
    try { localStorage.setItem('errasynth.lang', other.lang === 'en' ? 'en' : 'zh') } catch {}
  }
})
window.addEventListener('hashchange', navigate)
window.addEventListener('pageshow', e => { if (!e.persisted) navigate() })
filters.hidden = search.hidden = false
navigate()

// Native links keep working in browsers without <dialog> and when JS is disabled.
const viewer = document.getElementById('viewer')
if (typeof viewer.showModal === 'function') {
  const stage = viewer.querySelector('.viewport')
  const zoom = stage.querySelector('button')
  const photo = zoom.querySelector('img')
  for (const link of document.querySelectorAll('.screen')) link.addEventListener('click', event => {
    if (event.ctrlKey || event.metaKey || event.shiftKey || event.altKey) return
    event.preventDefault()
    photo.alt = link.querySelector('img').alt
    photo.src = link.href
    zoom.setAttribute('aria-pressed', 'false')
    viewer.showModal()
  })
  zoom.addEventListener('click', event => {
    const bounds = photo.getBoundingClientRect()
    const u = event.detail ? (event.clientX - bounds.left) / bounds.width : 0.5
    const v = event.detail ? (event.clientY - bounds.top) / bounds.height : 0.5
    const large = zoom.getAttribute('aria-pressed') === 'false'
    zoom.setAttribute('aria-pressed', large)
    if (large) {
      stage.scrollLeft = u * photo.clientWidth - stage.clientWidth / 2
      stage.scrollTop = v * photo.clientHeight - stage.clientHeight / 2
    }
  })
  viewer.addEventListener('click', event => {
    if (event.target === stage || event.target === viewer) viewer.close()
  })
  viewer.addEventListener('close', () => photo.removeAttribute('src'))
}
