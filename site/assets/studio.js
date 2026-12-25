const root = document.documentElement
const texts = document.querySelectorAll('[data-zh]')
const alts = document.querySelectorAll('[data-zh-alt]')
const langs = document.querySelectorAll('[data-lang]')
const title = document.title
const meta = document.querySelector('meta[name="description"]')
const desc = meta.content
for (const el of texts) el.dataset.en = el.textContent
for (const img of alts) img.dataset.enAlt = img.alt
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
  const showcase = document.getElementById('showcase-link')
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
translate(language)
for (const btn of langs) btn.onclick = () => {
  translate(btn.dataset.lang)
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
gallery.addEventListener('touchend', e => {
  if (!touch || e.touches.length) return
  const dx = e.changedTouches[0].clientX - touch.clientX
  const dy = e.changedTouches[0].clientY - touch.clientY
  if (Math.abs(dx) > 55 && Math.abs(dx) > 2 * Math.abs(dy)) show(current + (dx < 0 ? 1 : -1))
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
const winPanel = document.getElementById('windows')
const macPanel = document.getElementById('macos')
const platformTabs = document.getElementById('platform-tabs')
const choices = [...platformTabs.querySelectorAll('a')]
platformTabs.setAttribute('role', 'tablist')
for (const choice of choices) {
  const panel = document.getElementById(choice.getAttribute('aria-controls'))
  choice.setAttribute('role', 'tab')
  panel.setAttribute('role', 'tabpanel')
  panel.setAttribute('aria-labelledby', choice.id)
  choice.onkeydown = e => {
    const direction = {ArrowLeft:0, ArrowRight:1, Home:0, End:1}
    if (e.key === ' ') {
      e.preventDefault()
      choice.click()
    } else if (e.key in direction) {
      e.preventDefault()
      const index = e.key.startsWith('Arrow') ? 1 - choices.indexOf(choice) : direction[e.key]
      choices[index].focus()
    }
  }
}
let preference = 'windows'
try {
  if (localStorage.getItem('errasynth.platform') === 'macos') preference = 'macos'
} catch {}
function selectPlatform(name) {
  for (const choice of choices) {
    const selected = choice.hash === '#' + name
    choice.setAttribute('aria-selected', selected)
    choice.tabIndex = selected ? 0 : -1
  }
  platform.value = name
  winPanel.hidden = name !== 'windows'
  macPanel.hidden = name !== 'macos'
}
platform.parentElement.hidden = false
function rememberPlatform(name) {
  preference = name
  selectPlatform(name)
  try { localStorage.setItem('errasynth.platform', preference) } catch {}
}
for (const choice of choices) {
  choice.onclick = e => {
    if (!e.ctrlKey && !e.metaKey && !e.shiftKey && !e.altKey) rememberPlatform(choice.hash.slice(1))
  }
}
platform.onchange = () => {
  rememberPlatform(platform.value)
  history.replaceState(null, '', '#' + preference)
}
function reveal() {
  const target = document.getElementById(location.hash.slice(1))
  const onMac = macPanel.contains(target)
  const onWin = winPanel.contains(target)
  selectPlatform(onMac ? 'macos' : onWin ? 'windows' : preference)
  const detail = target?.closest('details')
  if (detail) detail.open = true
  if (target === macPanel || target === winPanel || target?.id === 'mac-beta' || target?.id === 'mac-download') {
    document.getElementById('download').scrollIntoView()
  } else if (onMac || onWin) {
    target.scrollIntoView()
  }
}
window.addEventListener('hashchange', reveal)
window.addEventListener('pageshow', reveal)
reveal()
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
