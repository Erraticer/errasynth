const root = document.documentElement
const texts = document.querySelectorAll('[data-zh]')
const alts = document.querySelectorAll('[data-zh-alt]')
const langs = document.querySelectorAll('[data-lang]')
const title = root.dataset.titleEn ?? document.title
const meta = document.querySelector('meta[name="description"]')
const desc = meta.dataset.enContent ?? meta.content
for (const el of texts) el.dataset.en ??= el.textContent
for (const img of alts) img.dataset.enAlt ??= img.alt
const channel = document.getElementById('channel')
const downloadLinks = document.querySelectorAll('[data-href-zh]')
let preferredChannel
try { preferredChannel = localStorage.getItem('errasynth.channel') } catch {}
function setChannel(value) {
  channel.value = value
  for (const link of downloadLinks) {
    link.href = value === 'mirror' ? link.dataset.hrefZh : link.dataset.hrefEn
  }
}
channel.onchange = () => {
  preferredChannel = channel.value
  setChannel(preferredChannel)
  try { localStorage.setItem('errasynth.channel', preferredChannel) } catch {}
}
channel.parentElement.hidden = false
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
  setChannel(['github', 'mirror'].includes(preferredChannel) ? preferredChannel : (zh ? 'mirror' : 'github'))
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
function selectPlatform(name) {
  choices.forEach((choice, i) => {
    const selected = downloads[i].id === name
    choice.setAttribute('aria-selected', selected)
    choice.tabIndex = selected ? 0 : -1
    downloads[i].hidden = !selected
  })
  platform.value = name
  // Linux only has an instrument. Identify the Windows FX link before a click.
  fxLabel.hidden = name !== 'linux'
  fxLink.href = name === 'linux' ? '#windows' : '#download'
}
selectPlatform(preference)
platform.parentElement.hidden = false
function rememberPlatform(name) {
  preference = name
  selectPlatform(name)
  try { localStorage.setItem('errasynth.platform', preference) } catch {}
}
for (const choice of choices) {
  choice.onclick = e => {
    if (e.ctrlKey || e.metaKey || e.shiftKey || e.altKey) return
    rememberPlatform(choice.hash.slice(1))
    // Repeating an anchor skips hashchange and otherwise scrolls past the picker.
    if (choice.hash === location.hash) {
      e.preventDefault()
      reveal()
    }
  }
}
platform.onchange = () => {
  rememberPlatform(platform.value)
  history.replaceState(null, '', '#' + preference)
}
function reveal() {
  const target = document.getElementById(location.hash.slice(1))
  if (chineseHome && !target && location.hash === '#listen') {
    document.getElementById('showcase').scrollIntoView()
    return
  }
  const owner = downloads.find(panel => panel.contains(target))
  // Generic anchors such as #download keep the active deep-linked panel.
  if (owner) selectPlatform(owner.id)
  const detail = target?.closest('details')
  if (detail) detail.open = true
  if (owner && (target === owner || ['mac-beta', 'mac-download', 'linux-pilot', 'linux-download'].includes(target.id))) {
    document.getElementById('download').scrollIntoView()
  } else if (owner) {
    target.scrollIntoView()
  }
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
