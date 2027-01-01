// Keep guide topics addressable and translatable. All steps remain in the static HTML.
const languageLink = document.getElementById('guide-language')
const alternate = languageLink.getAttribute('href')
const guide = document.getElementById('agent')
const platforms = [...guide.querySelectorAll('details')]
function syncGuide() {
  const target = document.getElementById(location.hash.slice(1))
  languageLink.href = alternate + (target ? location.hash : '')
  const platform = platforms.includes(target) ? target : platforms[0]
  for (const item of platforms) item.open = item === platform
  if (guide.contains(target)) guide.scrollIntoView({block:'start'})
}
for (const item of platforms) {
  item.querySelector('summary').addEventListener('click', () => {
    // Keep a reader switching methods on the current topic and in the same language.
    const hash = item.open ? '#agent' : '#' + item.id
    if (!item.open) for (const other of platforms) if (other !== item) other.open = false
    history.replaceState(null, '', hash)
    languageLink.href = alternate + hash
  })
}
syncGuide()
window.addEventListener('hashchange', syncGuide)
window.addEventListener('pageshow', syncGuide)

// This example contains no instance details. Copy only on request and never read the clipboard.
const ask = document.getElementById('agent-copy')
if (ask) {
  const question = document.getElementById('agent-question')
  const status = document.getElementById('agent-status')
  const zh = document.documentElement.lang.startsWith('zh')
  ask.hidden = false
  ask.addEventListener('click', async () => {
    try {
      await navigator.clipboard.writeText(question.textContent)
      status.textContent = zh ? '已复制核对问题' : 'Question copied'
    } catch {
      const range = document.createRange()
      range.selectNodeContents(question)
      const sel = window.getSelection()
      sel.removeAllRanges()
      sel.addRange(range)
      status.textContent = zh ? '请手动复制所选问题' : 'Copy the selected question manually'
    }
  })
}
