const root = document.documentElement
const texts = document.querySelectorAll('[data-zh]')
const alts = document.querySelectorAll('[data-zh-alt]')
const langs = document.querySelectorAll('[data-lang]')
const title = root.dataset.titleEn ?? document.title
const meta = document.querySelector('meta[name="description"]')
const desc = meta.dataset.enContent ?? meta.content
for (const el of texts) el.dataset.en ??= el.textContent
for (const img of alts) img.dataset.enAlt ??= img.alt
// The official URL always remains usable, including before the lookup and without JS.
// A user's explicit choice wins over network location and display language.
function setupDownloads() {
  const picker = document.getElementById('channel')
  const library = document.getElementById('sessions-channel')
  const prefix = picker.dataset.mirror
  if (!prefix || !library) return
  const selectors = [picker, library]
  const labels = {zh: ['自动 · GitHub 直连', '自动 · 第三方中转'], en: ['Auto · GitHub', 'Auto · Third-party mirror']}
  const key = 'errasynth.channel'
  const releases = /^https:\/\/github\.com\/Erraticer\/errasynth\/releases\/download\/v\d+\.\d+\.\d+(?:-(?:linux-pilot|macos-beta)\.\d+)?\/[\w.-]+\.(?:exe|zip|tar\.gz)$/
  // Keep the checksum source, documentation, history and app update URLs independent.
  const links = [...document.querySelectorAll('#download a[href], #sessions-download')]
    .filter(a => !a.hasAttribute('data-official') && releases.test(a.href))
    .map(a => [a, a.href])
  let choice = 'auto'
  try {
    const saved = localStorage.getItem(key)
    if (saved === 'github' || saved === 'mirror') choice = saved
  } catch {}
  let localMirror = false
  let lookup
  function apply() {
    const useMirror = choice === 'mirror' || (choice === 'auto' && localMirror)
    for (const [link, direct] of links) link.href = useMirror ? prefix + direct : direct
    for (const select of selectors) {
      select.value = choice
      const auto = select.options[0]
      auto.dataset.zh = labels.zh[+localMirror]
      auto.dataset.en = labels.en[+localMirror]
      auto.textContent = auto.dataset[root.lang === 'zh-Hans' ? 'zh' : 'en']
    }
  }
  async function locate() {
    if (location.origin !== 'https://errasynth.pages.dev' || !window.AbortController) return
    const controller = new AbortController()
    const timer = setTimeout(() => controller.abort(), 1500)
    try {
      // Only read the country code from this site's own edge. Never persist the response.
      const res = await fetch('/cdn-cgi/trace', {mode:'same-origin', credentials:'omit',
        referrerPolicy:'no-referrer', cache:'no-store', redirect:'error', signal:controller.signal})
      if (!res.ok || !/^text\/plain\b/i.test(res.headers.get('content-type') || '')) return
      const matches = (await res.text()).match(/^loc=[^\r\n]*\r?$/gm)
      localMirror = matches?.length === 1 && matches[0].trim() === 'loc=CN'
      if (choice === 'auto') apply()
    } catch {
      // GitHub is already selected. No delay, extra IP lookup service or automatic retry.
    } finally { clearTimeout(timer) }
  }
  function refresh() {
    apply()
    if (choice === 'auto' && !lookup) lookup = locate()
  }
  for (const select of selectors) {
    select.parentElement.hidden = false
    select.onchange = () => {
      choice = select.value
      try {
        if (choice === 'auto') localStorage.removeItem(key)
        else localStorage.setItem(key, choice)
      } catch {}
      refresh()
    }
  }
  refresh()
}
function translate(lang) {
  const zh = lang === 'zh'
  document.getElementById('guide-link').href = zh ? '/zh/guide/' : '/guide/'
  const showcase = document.getElementById('showcase-page')
  if (showcase) showcase.href = zh ? showcase.dataset.zhHref : '/showcase/'
  root.lang = zh ? 'zh-Hans' : 'en'
  document.title = zh ? root.dataset.titleZh : title
  meta.content = zh ? meta.dataset.zhContent : desc
  for (const el of texts) el.textContent = el.dataset[lang]
  for (const img of alts) img.alt = img.dataset[lang + 'Alt']
  for (const btn of langs) btn.setAttribute('aria-pressed', btn.dataset.lang === lang)
}
let language
try { language = localStorage.getItem('errasynth.lang') } catch {}
if (!['zh','en'].includes(language)) language = /^zh/i.test(navigator.language) ? 'zh' : 'en'
// Follow the language of a local guide or changelog for this visit only.
const fromPage = document.referrer && new URL(document.referrer)
if (fromPage?.origin === location.origin && performance.getEntriesByType('navigation')[0]?.type === 'navigate') {
  const route = fromPage.pathname.match(/^\/(zh\/)?(?:guide|changelog)\/$/)
  if (route) language = route[1] ? 'zh' : 'en'
}
// The Chinese home link applies to this visit without changing the visitor's preference.
const chineseHome = location.pathname === '/zh/' || location.pathname === '/zh'
if (chineseHome) language = 'zh'
translate(language)
setupDownloads()
for (const btn of langs) btn.onclick = () => {
  translate(btn.dataset.lang)
  if (address) address.hidden = true
  try { localStorage.setItem('errasynth.lang', btn.dataset.lang) } catch {}
}

const tabs = [...document.querySelectorAll('.gallery [role=tab]')]
const panels = document.querySelectorAll('.gallery [role=tabpanel]')
let current = 0
function show(index) {
  current = (index + tabs.length) % tabs.length
  tabs.forEach((tab, i) => {
    tab.setAttribute('aria-selected', i === current)
    tab.tabIndex = i === current ? 0 : -1
    panels[i].hidden = i !== current
  })
  document.querySelector('#position').textContent = String(current + 1).padStart(2, '0') + ' / ' + tabs.length
}
tabs.forEach((tab, i) => {
  tab.onclick = () => show(i)
  tab.onkeydown = e => {
    const move = {ArrowLeft:i-1, ArrowRight:i+1, Home:0, End:tabs.length-1}
    if (!(e.key in move)) return
    e.preventDefault()
    show(move[e.key])
    tabs[current].focus()
  }
})
show(0)
document.querySelector('.prev').onclick = () => show(current-1)
document.querySelector('.next').onclick = () => show(current+1)

const gallery = document.querySelector('.gallery')
let touch
gallery.addEventListener('touchstart', e => {
  touch = e.touches.length === 1 ? e.touches[0] : null
}, {passive:true})
function horizontalDrag(point) {
  const dx = point.clientX - touch.clientX
  const dy = point.clientY - touch.clientY
  return Math.abs(dx) > 2 * Math.abs(dy) ? dx : 0
}
// Keep a horizontal gallery gesture from turning into browser Back.
gallery.addEventListener('touchmove', e => {
  if (touch && e.cancelable && e.touches.length === 1 && Math.abs(horizontalDrag(e.touches[0])) > 8) {
    e.preventDefault()
  }
}, {passive:false})
gallery.addEventListener('touchcancel', () => { touch = null })
gallery.addEventListener('touchend', e => {
  if (!touch || e.touches.length) return
  const dx = horizontalDrag(e.changedTouches[0])
  if (Math.abs(dx) > 55) show(current + (dx < 0 ? 1 : -1))
  touch = null
}, {passive:true})

const dialog = document.querySelector('dialog')
const full = dialog.querySelector('img')
for (const button of document.querySelectorAll('.zoom,.enlarge')) {
  button.onclick = () => {
    const img = button.closest('figure,article').querySelector('img')
    full.src = img.src
    full.alt = img.alt
    dialog.setAttribute('aria-label', img.alt)
    dialog.showModal()
  }
}
dialog.onclick = e => { if (e.target !== full) dialog.close() }
const platform = document.getElementById('platform')
const platformTabs = document.getElementById('platform-tabs')
const choices = [...platformTabs.querySelectorAll('a[aria-controls]')]
const downloads = choices.map(tab => document.getElementById(tab.getAttribute('aria-controls')))
const fxLink = document.querySelector('#fx a.more')
const fxLabel = document.getElementById('fx-platform')
platformTabs.setAttribute('role', 'tablist')
choices.forEach((choice, i) => {
  const panel = downloads[i]
  choice.setAttribute('role', 'tab')
  panel.setAttribute('role', 'tabpanel')
  panel.setAttribute('aria-labelledby', choice.id)
  choice.onkeydown = e => {
    const length = choices.length
    const move = {ArrowLeft:i-1, ArrowRight:i+1, Home:0, End:length-1}
    if (e.key === ' ') {
      e.preventDefault()
      choice.click()
    } else if (Object.hasOwn(move, e.key)) {
      e.preventDefault()
      choices[(move[e.key] + length) % length].focus()
    }
  }
})
let preference = 'windows'
try {
  const saved = localStorage.getItem('errasynth.platform')
  if (downloads.some(panel => panel.id === saved)) preference = saved
} catch {}
// One release-notes link next to the platform switch. With scripts disabled
// each pair stays inside its own section, beside the corresponding packages.
const headingBar = document.querySelector('.download-title')
const histories = downloads.map(panel => panel.querySelector('.platform-notes'))
headingBar.append(...histories)
const mac = document.getElementById('macos')
const chips = [...mac.querySelectorAll('.chip-links a')]
const builds = chips.map(a => document.getElementById(a.getAttribute('aria-controls')))
const available = id => builds.some(el => el.id === id && !el.querySelector('.unavailable'))
let preferredCPU = 'macos-arm64'
try {
  const saved = localStorage.getItem('errasynth.cpu')
  if (available(saved)) preferredCPU = saved
} catch {}
let selectedCPU = preferredCPU
function selectCPU(id) {
  selectedCPU = id
  mac.dataset.chip = id
  for (const [i, build] of builds.entries()) {
    build.hidden = build.id !== id
    if (build.hidden) chips[i].removeAttribute('aria-current')
    else chips[i].setAttribute('aria-current', 'true')
  }
}
function selectPlatform(name, cpu = selectedCPU) {
  choices.forEach((choice, i) => {
    const selected = downloads[i].id === name
    choice.setAttribute('aria-selected', selected)
    choice.tabIndex = selected ? 0 : -1
    downloads[i].hidden = histories[i].hidden = !selected
  })
  platform.value = name
  selectCPU(cpu)
  // FX is a separate Windows package and ships with each verified Mac instrument.
  const macFX = name === 'macos' && available(cpu)
  fxLabel.hidden = name === 'windows' || macFX
  fxLink.href = macFX ? '#' + cpu : '#windows-fx'
}
selectPlatform(preference)
platform.parentElement.hidden = false
function rememberPlatform(name) {
  preference = name
  selectPlatform(name, preferredCPU)
  try { localStorage.setItem('errasynth.platform', preference) } catch {}
}
for (const choice of choices) {
  choice.onclick = e => {
    if (e.ctrlKey || e.metaKey || e.shiftKey || e.altKey) return
    rememberPlatform(choice.hash.slice(1))
    if (choice.hash === location.hash) {
      e.preventDefault()
      reveal()
    }
  }
}
platform.onchange = () => {
  rememberPlatform(platform.value)
  history.replaceState(null, '', '#' + preference)
  orderPackages()
}
for (const a of chips) {
  a.onclick = e => {
    if (e.ctrlKey || e.metaKey || e.shiftKey || e.altKey) return
    const id = a.hash.slice(1)
    if (available(id)) {
      preferredCPU = id
      try { localStorage.setItem('errasynth.cpu', id) } catch {}
    }
    if (a.hash === location.hash) {
      e.preventDefault()
      reveal()
    }
  }
}
// On narrow screens, put the requested Windows package first, in DOM and tab
// order. Both cards then share the same visible version and channel controls.
const stacked = matchMedia('(max-width:820px)')
const synthCard = document.getElementById('windows-synth')
const fxCard = document.getElementById('windows-fx')
function orderPackages() {
  const first = stacked.matches && ['#windows-fx', '#fx-download'].includes(location.hash) ? fxCard : synthCard
  if (first.previousElementSibling) first.parentElement.prepend(first)
}
stacked.addEventListener('change', orderPackages)
function landOn(owner, target) {
  // Keep the switch and the warning in view if possible. On short screens
  // bring the chosen package into view without dropping the user on its sibling.
  const fx = target.closest('#windows-fx')
  const card = fx || (owner === mac ? document.getElementById(selectedCPU) : owner)
  const action = card.querySelector('.primary,.unavailable')
  const heading = document.getElementById('download')
  if (!action) return heading.scrollIntoView()
  const limit = action.getBoundingClientRect().bottom - innerHeight + 12
  const candidates = [heading, owner, card, card.querySelector('article,.mac-card,.native-card')]
  const first = candidates.find(el => el && el.getBoundingClientRect().top >= limit)
  if (first) first.scrollIntoView()
  else action.scrollIntoView({block:'end'})
}
function reveal() {
  const target = document.getElementById(location.hash.slice(1))
  if (chineseHome && !target && location.hash === '#listen') {
    document.getElementById('showcase').scrollIntoView()
    return
  }
  const owner = downloads.find(panel => panel.contains(target))
  if (!owner) return
  if (owner.id === 'windows' && (target === owner || target.closest('#windows-fx'))) orderPackages()
  const build = builds.find(el => el.contains(target))
  // An explicit architecture always wins over the visitor's saved preference.
  selectPlatform(owner.id, build ? build.id : owner === mac ? preferredCPU : selectedCPU)
  const detail = target.closest('details')
  if (detail) detail.open = true
  const entry = target === owner || target === build || [
    'windows-fx', 'fx-download', 'mac-beta', 'mac-download', 'intel-download',
    'linux-x86_64', 'linux-pilot', 'linux-download'
  ].includes(target.id)
  if (entry) landOn(owner, target)
  else target.scrollIntoView()
}
window.addEventListener('hashchange', reveal)
window.addEventListener('pageshow', reveal)
reveal()

// A shared link opens the same library regardless of platform or download channel.
const share = document.getElementById('sessions-share')
const address = document.getElementById('sessions-address')
if (share && address) {
  let timer
  const reset = () => { share.textContent = root.lang === 'zh-Hans' ? share.dataset.zh : share.dataset.en }
  share.hidden = false
  share.onclick = async () => {
    const lang = root.lang
    const path = lang === 'zh-Hans' ? '/zh/#sessions' : '/#sessions'
    const url = new URL(path, document.querySelector('link[rel=canonical]').href).href
    clearTimeout(timer)
    reset()
    address.hidden = true
    try {
      await navigator.clipboard.writeText(url)
      if (root.lang !== lang) return
      share.textContent = lang === 'zh-Hans' ? '已复制' : 'Copied'
      timer = setTimeout(reset, 1600)
    } catch {
      if (root.lang !== lang) return
      address.textContent = url
      address.hidden = false
      getSelection().selectAllChildren(address)
    }
  }
}
for (const copy of document.querySelectorAll('[data-copy]')) {
  const group = copy.parentElement
  const status = group.querySelector('.copied')
  let timer
  copy.hidden = false
  copy.onclick = async () => {
    try {
      await navigator.clipboard.writeText(copy.dataset.copy)
      clearTimeout(timer)
      status.classList.add('on')
      timer = setTimeout(() => status.classList.remove('on'), 1600)
    } catch {
      const range = document.createRange()
      range.selectNodeContents(group.querySelector('.num'))
      getSelection().removeAllRanges()
      getSelection().addRange(range)
    }
  }
}
