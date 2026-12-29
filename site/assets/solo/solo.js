// One stream for the entire preview. Loading starts only on a play gesture.
(() => {
  'use strict'
  const host = document.getElementById('listen')
  const data = window.ErraFactory
  if (!host || !data?.rows?.length) return
  const tracks = data.rows.map(([name,type,style,bpm,ms], index) => ({
    name, type:data.types[type], style:data.styles[style], bpm, duration:ms / 1000, index,
    file:'factory-' + name.toLowerCase().replace(/[^a-z0-9]+/g, '-').replace(/^-|-$/g, '') + '-solo.mp3',
    wave:data.first[index]
  }))
  const batches = window.ErraFactoryWaves = []
  const pending = new Set()
  const peaksBase = new URL('waves/', document.currentScript.src)
  const base = new URL('audio/', document.currentScript.src)
  function assetURL(file, folder) {
    const url = new URL(file, folder)
    const revision = data.versions?.[file]
    if (revision) url.searchParams.set('v', revision)
    return url.href
  }
  const $ = id => document.getElementById('solo-' + id)
  const t = (zh, en) => document.documentElement.lang.startsWith('zh') ? zh : en
  const types = {Keys:'键盘', Lead:'主音', Bass:'低音', Pluck:'拨弦',
    Organ:'风琴', Synth:'合成音', Pad:'铺底', Percussion:'打击',
    Strings:'弦乐', Sequence:'序列', Brass:'铜管', FX:'音效'}
  const typeName = key => t(types[key] || key, key)
  const time = n => Math.floor(n / 60) + ':' + String(Math.floor(n % 60)).padStart(2, '0')
  const set = (id, text) => { if ($(id).textContent !== text) $(id).textContent = text }
  const icon = playing => '<svg viewBox="0 0 24 24" aria-hidden="true"><path d="' +
    (playing ? 'M5 4h5v16H5zM14 4h5v16h-5z' : 'M6 3v18l15-9z') + '"/></svg>'
  const buttons = new Map()
  const limit = 6
  // Picks reference the original track objects. Their display order never reorders the library.
  const picks = data.picks?.length ? data.picks.map(([index, wave]) => {
    const row = tracks[index]
    if (wave) row.wave = wave
    return row
  }) : tracks.slice(0, limit * 2)
  let track = picks[0], list = picks, page = 0, all = false
  let sound = null, state = 'idle', position = 0, slowTimer, failTimer
  const pageOf = row => Math.floor(Math.max(0, list.indexOf(row)) / limit)
  const active = () => state === 'playing' || state === 'loading' || state === 'slow'
  const reduced = matchMedia('(prefers-reduced-motion: reduce)')

  // Draw the recorded peaks once per clip and width. Move only the playhead.
  const canvas = $('wave'), ctx = canvas.getContext('2d')
  const meter = document.createElement('canvas')
  let frame = 0, visible = true, hover = null
  function peaks() {
    const dpr = Math.min(2, devicePixelRatio || 1)
    const w = Math.round(canvas.clientWidth * dpr), h = Math.round(canvas.clientHeight * dpr)
    if (!w || !h) return
    canvas.width = meter.width = w
    canvas.height = meter.height = h
    const g = meter.getContext('2d')
    if (!track.wave) return
    const wave = track.wave, step = w / wave.length
    const tint = g.createLinearGradient(0, 0, w, 0)
    tint.addColorStop(0, '#83f1d7')
    tint.addColorStop(.52, '#89ddfa')
    tint.addColorStop(1, '#c1a4ff')
    g.strokeStyle = tint
    g.lineWidth = Math.min(step * .61, dpr * 3)
    g.lineCap = 'round'
    g.beginPath()
    wave.forEach((v, i) => {
      const x = (i + .5) * step, y = Math.max(.2, v * h * .0045)
      g.moveTo(x, h / 2 - y)
      g.lineTo(x, h / 2 + y)
    })
    g.stroke()
    paint()
  }
  function paint() {
    const {width:w, height:h} = canvas
    if (!w || !h || !meter.width || !meter.height) return
    const x = w * position
    ctx.clearRect(0, 0, w, h)
    ctx.globalAlpha = position ? .36 : .94
    ctx.drawImage(meter, 0, 0)
    ctx.globalAlpha = 1
    if (hover !== null) {
      const point = Math.round(w * hover)
      ctx.fillStyle = '#c2a3ffa8'
      ctx.fillRect(Math.min(w - 2, point), 0, 2, h)
    }
    if (!position) return
    ctx.drawImage(meter, 0, 0, x, h, 0, 0, x, h)
    if (!reduced.matches && state === 'playing') {
      const light = ctx.createRadialGradient(x, h / 2, 0, x, h / 2, h * .7)
      light.addColorStop(0, '#aefff636')
      light.addColorStop(1, '#9bbcff00')
      ctx.fillStyle = light
      ctx.fillRect(0, 0, w, h)
    }
    ctx.fillStyle = '#fff'
    ctx.fillRect(Math.min(w - 2, x), 0, 2, h)
  }
  function progress() {
    const elapsed = time(position * track.duration)
    const end = time(Math.round(track.duration))
    set('now', elapsed)
    set('end', end)
    $('position').value = Math.round(position * 1000)
    $('position').setAttribute('aria-valuetext', elapsed + ' / ' + end)
    paint()
  }
  function tick() {
    if (state !== 'playing' || !visible || reduced.matches || document.hidden) return
    if (sound?.duration) {
      position = Math.min(1, sound.currentTime / sound.duration)
      paint()
    }
    frame = requestAnimationFrame(tick)
  }
  function animate() {
    cancelAnimationFrame(frame)
    tick()
  }
  function previewPoint(e) {
    if (e.pointerType === 'touch') return
    const r = $('position').getBoundingClientRect()
    const ratio = Math.max(0, Math.min(1, (e.clientX - r.left) / r.width))
    $('tip').style.left = Math.min(r.width - 24, Math.max(24, ratio * r.width)) + 'px'
    set('tip', time(ratio * track.duration))
    $('tip').hidden = false
    hover = ratio
    paint()
  }
  $('position').onpointermove = previewPoint
  $('position').onpointerleave = $('position').onpointercancel = () => {
    $('tip').hidden = true
    hover = null
    paint()
  }
  $('position').oninput = e => {
    position = e.target.value / 1000
    if (sound?.duration) sound.currentTime = position * sound.duration
    progress()
  }
  function mini(b, row) {
    const points = row.wave
    if (!points) { b.querySelector('.solo-mini path').removeAttribute('d'); return }
    let path = ''
    for (let i = 0; i < 40; i++) {
      const v = Math.max(.35, Math.max(...points.slice(i * 3, i * 3 + 3)) * .13)
      path += 'M' + (1 + i * 3) + ' ' + (15 - v).toFixed(1) + 'v' + (2 * v).toFixed(1)
    }
    b.querySelector('.solo-mini path').setAttribute('d', path)
  }
  // Request drawing data for the visible rows. Audio still requires a play action.
  function requestPeaks(row) {
    if (row.wave) return
    const i = Math.floor((row.index - data.first.length) / data.batch)
    if (pending.has(i)) return
    pending.add(i)
    const script = document.createElement('script')
    function done() { script.remove(); pending.delete(i) }
    script.onerror = done
    script.onload = () => {
      done()
      const chunk = batches[i]
      if (!Array.isArray(chunk)) return
      const start = data.first.length + i * data.batch
      chunk.forEach((wave, j) => { tracks[start + j].wave = wave })
      delete batches[i]
      for (const [item,b] of buttons) {
        if (item.wave) mini(b, item)
      }
      if (track.index >= start && track.index < start + chunk.length) peaks()
    }
    script.src = assetURL((data.waveBase || data.rev) + '-' + i + '.js', peaksBase)
    document.head.append(script)
  }
  function paintState() {
    const playing = active()
    host.dataset.state = state
    const action = on => on ? t('暂停 ', 'Pause ') : t('播放 ', 'Play ')
    $('play').innerHTML = icon(playing)
    $('play').setAttribute('aria-label', (state === 'failed' ? t('重试 ', 'Retry ') : action(playing)) + track.name)
    $('play').setAttribute('aria-busy', String(state === 'loading' || state === 'slow'))
    set('message', state === 'failed' ? t('暂时无法播放，点播放键重试。', 'Can’t play this clip. Press play to retry.') :
      state === 'slow' ? t('正在缓冲，点暂停可取消。', 'Buffering… Press pause to cancel.') : '')
    for (const [row,b] of buttons) {
      const selected = track === row, on = selected && playing
      b.setAttribute('aria-current', String(selected))
      b.setAttribute('aria-pressed', String(on))
      const retry = selected && state === 'failed'
      const label = retry ? t('重试 ', 'Retry ') : action(on)
      b.setAttribute('aria-label', label + row.name + ' · ' + typeName(row.type) + ' · ' + row.style)
      b.querySelector('small').textContent = retry ? t('播放失败，点此重试', 'Can’t play. Tap to retry') :
        selected && state === 'slow' ? t('正在缓冲…', 'Buffering…') : typeName(row.type) + ' · ' + row.style
      b.querySelector('.solo-symbol').innerHTML = icon(on)
    }
    progress()
    animate()
  }
  function refresh() {
    requestPeaks(track)
    set('name', track.name)
    set('current', track.name)
    $('current').setAttribute('aria-label', t('定位当前音色 ', 'Show current sound ') + track.name)
    $('current').disabled = !list.length
    set('meta', typeName(track.type) + '  ·  ' + track.style + '  ·  ' + track.bpm + ' BPM')
    const filtered = $('type').value || $('style').value || $('search').value
    host.querySelector('.solo-tools').hidden = !all
    $('picks').setAttribute('aria-pressed', String(!all))
    $('all').setAttribute('aria-pressed', String(all))
    set('all', t('全部 ', 'All ') + tracks.length.toLocaleString('en-US'))
    const count = t(list.length + ' 个音色', list.length + (list.length === 1 ? ' sound' : ' sounds'))
    set('count', count)
    $('reset').hidden = !filtered
    $('reset').setAttribute('aria-label', t('重置筛选，查看全部音色','Reset filters to show all sounds'))
    $('empty').hidden = !!list.length
    $('random').disabled = $('play').disabled = $('position').disabled = !list.length
    host.classList.toggle('solo-empty', !list.length)
    host.querySelector('.solo-nav').hidden = !list.length
    $('back').hidden = $('forward').hidden = list.length <= limit
    $('back').disabled = page === 0
    $('forward').disabled = (page + 1) * limit >= list.length
    $('page').hidden = list.length <= limit
    $('total').hidden = !$('page').hidden
    set('total', count)
    $('page').value = page
    $('previous').disabled = $('next').disabled = list.length < 2
    for (const [row,b] of buttons) {
      b.querySelector('time').textContent = time(Math.round(row.duration))
      requestPeaks(row)
      mini(b, row)
    }
    peaks()
    paintState()
  }

  // Drop callbacks from any previous selection, even if its network request resolves late.
  function clearTimers() {
    clearTimeout(slowTimer)
    clearTimeout(failTimer)
  }
  function release() {
    clearTimers()
    const old = sound
    sound = null
    if (old) { old.pause(); old.removeAttribute('src'); old.load() }
    state = 'idle'
    position = 0
  }
  function pause() {
    if (!sound || !active()) return
    clearTimers()
    if (sound.duration) position = sound.currentTime / sound.duration
    state = 'paused'
    sound.pause()
    paintState()
  }
  function play() {
    document.dispatchEvent(new CustomEvent('erra:preview', {detail:'solo'}))
    const a = sound || new Audio()
    const fresh = !sound
    sound = a
    function fail() {
      if (a !== sound || !active()) return
      release()
      state = 'failed'
      paintState()
    }
    function wait() {
      if (a !== sound) return
      clearTimers()
      state = 'loading'
      paintState()
      slowTimer = setTimeout(() => {
        if (a === sound && state === 'loading') { state = 'slow'; paintState() }
      }, 650)
      failTimer = setTimeout(fail, 15000)
    }
    if (position >= 1) position = 0
    a.onloadedmetadata = () => {
      if (a === sound && a.duration && position > 0) a.currentTime = position * a.duration
    }
    a.onplaying = () => {
      if (a !== sound || a.paused) return
      clearTimers()
      state = 'playing'
      paintState()
    }
    a.onwaiting = () => {
      if (a === sound && !a.paused && state === 'playing') wait()
    }
    a.ontimeupdate = () => {
      if (a === sound && a.duration && !a.paused) {
        position = Math.min(1, a.currentTime / a.duration)
        progress()
      }
    }
    a.onpause = () => { if (a === sound && !a.ended && a.paused) pause() }
    a.onended = () => { if (a === sound) { release(); paintState() } }
    a.onerror = fail
    wait()
    if (fresh) {
      a.preload = 'none'
      a.src = assetURL(track.file, base)
    } else if (a.duration) a.currentTime = position * a.duration
    a.play().catch(e => { if (e.name !== 'AbortError') fail() })
  }
  function choose(row, step = false) {
    if (row === track && active() && !step) { pause(); return }
    if (row !== track || step) {
      release()
      track = row
      const target = pageOf(row)
      if (target !== page) {
        page = target
        rebuild()
      } else refresh()
    }
    play()
  }
  function rebuild() {
    buttons.clear()
    $('items').replaceChildren()
    $('page').replaceChildren()
    for (let i = 0; i < list.length; i += limit) {
      const label = (i + 1) + '–' + Math.min(list.length, i + limit) + ' / ' + list.length
      $('page').add(new Option(label, i / limit))
    }
    for (const row of list.slice(page * limit, (page + 1) * limit)) {
      const b = document.createElement('button')
      b.className = 'solo-row'
      b.type = 'button'
      b.innerHTML = '<span class="solo-symbol"></span><span class="solo-info"><strong></strong><small></small></span>' +
        '<svg class="solo-mini" viewBox="0 0 120 30" aria-hidden="true"><path/></svg><time></time>'
      b.querySelector('strong').textContent = row.name
      b.onclick = () => choose(row)
      $('items').append(b)
      buttons.set(row, b)
    }
    refresh()
  }
  function language() {
    $('random').title = t('从当前结果中随机播放一个音色', 'Play one random sound from the current results')
    $('search').placeholder = t('搜音色或风格', 'Sound or style')
    $('search').setAttribute('aria-label', t('搜索全部音色或风格', 'Search all sounds or styles'))
    $('page').setAttribute('aria-label', t('跳到指定页', 'Jump to page'))
    const style = $('style').value
    $('style').replaceChildren(new Option(t('全部风格','All styles'), ''))
    for (const genre of [...new Set(tracks.map(r => r.style))].sort()) $('style').add(new Option(genre, genre))
    $('style').value = style
    $('style').setAttribute('aria-label', t('按风格筛选','Filter by style'))
    const value = $('type').value
    $('type').replaceChildren(new Option(t('全部类型','All types'), ''))
    for (const key of new Set(tracks.map(r => r.type))) $('type').add(new Option(typeName(key), key))
    $('type').value = value
    $('type').setAttribute('aria-label', t('按乐器类型筛选', 'Filter by sound type'))
    $('position').setAttribute('aria-label', t('播放位置', 'Playback position'))
    $('previous').setAttribute('aria-label', t('上一个音色', 'Previous sound'))
    $('next').setAttribute('aria-label', t('下一个音色', 'Next sound'))
    $('items').setAttribute('aria-label', t('原厂预设列表', 'Factory presets'))
    refresh()
  }
  // When a long list shrinks, keep the first match or empty message below sticky controls.
  const bar = host.querySelector('.solo-bar')
  function revealResults() {
    const first = $('items').firstElementChild || $('empty')
    const rect = first.getBoundingClientRect()
    if (rect.top + 1 < Math.max(0, bar.getBoundingClientRect().bottom) || rect.bottom > innerHeight) {
      bar.parentElement.scrollIntoView({block:'start'})
    }
  }
  function filter() {
    const key = $('type').value, style = $('style').value
    const name = $('search').value.trim().toLowerCase().replace(/\s+/g, ' ')
    list = (all ? tracks : picks).filter(r => (!key || r.type === key) &&
      (!style || r.style === style) && (r.name.toLowerCase().includes(name) || r.style.toLowerCase().includes(name)))
    if (!list.includes(track)) {
      release()
      if (list.length) track = list[0]
    }
    page = pageOf(track)
    rebuild()
    revealResults()
  }
  $('type').onchange = $('style').onchange = filter
  function scope(full) {
    all = full
    // An idle reader starts on page one. A playing or paused clip stays in view.
    if (state === 'idle') track = (full ? tracks : picks)[0]
    $('type').value = $('style').value = $('search').value = ''
    filter()
  }
  $('picks').onclick = () => scope(false)
  $('all').onclick = () => scope(true)
  $('reset').onclick = () => {
    scope(true)
    $('all').focus({preventScroll:true})
  }
  $('search').oninput = e => {
    if (e.isComposing) return
    all = true
    filter()
  }
  $('search').addEventListener('compositionend', $('search').oninput)
  $('search').onkeydown = e => {
    if (e.key === 'Enter' && !e.isComposing) {
      e.preventDefault()
      $('items').firstElementChild?.focus()
    }
  }
  function browse(target, event) {
    if (target < 0 || target * limit >= list.length) return
    page = target
    rebuild()
    const first = $('items').firstElementChild
    if (event.currentTarget !== $('page') && (!event.detail || event.currentTarget.disabled)) {
      first.focus({preventScroll:true})
    }
    revealResults()
  }
  $('back').onclick = e => browse(page - 1, e)
  $('forward').onclick = e => browse(page + 1, e)
  $('page').onchange = e => browse(Number(e.target.value), e)
  $('items').addEventListener('keydown', e => {
    if (!['ArrowDown','ArrowUp','Home','End'].includes(e.key)) return
    const visible = [...buttons.values()]
    const i = visible.indexOf(e.target)
    if (i < 0) return
    e.preventDefault()
    const next = {Home:0, End:visible.length - 1, ArrowDown:i + 1, ArrowUp:i - 1}[e.key]
    visible[Math.max(0, Math.min(visible.length - 1, next))].focus()
  })
  // Draw without replacement. A new round cannot start with the previous pick.
  const rounds = new Map()
  let lastPick = null
  $('random').onclick = () => {
    if (!list.length) return
    if (!all) {
      all = true
      list = tracks
      page = pageOf(track)
      rebuild()
    }
    const group = list.length === tracks.length ? '*' : list.map(row => row.file).join('|')
    let bag = rounds.get(group)
    if (!bag?.length) {
      bag = list.slice()
      rounds.set(group, bag)
    }
    const remaining = bag.length
    let pos = Math.floor(Math.random() * remaining)
    if (remaining > 1 && bag[pos] === (lastPick || (active() ? track : null))) {
      pos = (pos + 1 + Math.floor(Math.random() * (remaining - 1))) % remaining
    }
    lastPick = bag[pos]
    bag[pos] = bag[remaining - 1]
    bag.pop()
    choose(lastPick, true)
  }
  $('current').onclick = () => {
    if (!list.length) return
    page = pageOf(track)
    rebuild()
    buttons.get(track)?.scrollIntoView({block:'center'})
  }
  $('play').onclick = () => active() ? pause() : play()
  $('previous').onclick = () => choose(list[(list.indexOf(track) + list.length - 1) % list.length], true)
  $('next').onclick = () => choose(list[(list.indexOf(track) + 1) % list.length], true)
  document.addEventListener('erra:preview', e => { if (e.detail !== 'solo') pause() })
  document.addEventListener('visibilitychange', () => {
    if (document.hidden) pause()
    animate()
  })
  window.addEventListener('pagehide', pause)
  reduced.addEventListener?.('change', animate)
  new MutationObserver(language).observe(document.documentElement, {attributes:true, attributeFilter:['lang']})
  new ResizeObserver(peaks).observe(canvas)
  if ('IntersectionObserver' in window) {
    new IntersectionObserver(entries => {
      visible = entries[entries.length - 1].isIntersecting
      animate()
    }).observe(canvas)
    // Keep the name with the controls as soon as the main title starts scrolling offscreen.
    new IntersectionObserver(entries => {
      $('current').hidden = entries[entries.length - 1].boundingClientRect.top >= 0
    }, {threshold:1}).observe($('name'))
  }
  host.hidden = false
  rebuild()
  language()
})()
