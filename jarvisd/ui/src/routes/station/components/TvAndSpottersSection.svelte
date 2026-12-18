<script>
  import styles from "./Station.module.css";

  let { data, busy, runAction, setBusyInput } = $props();

  let ytTvQuery = $state("");
  let lampaQuery = $state("");
  let kbText = $state("");
  let castUrl = $state("");

  let alThDraft = $state(null);
  let lonDraft = $state(null);
  let loffDraft = $state(null);
  let pdelDraft = $state(null);

  let tv = $derived(data?.tv || {});
  let spData = $derived(data?.spotters || {});
  let alSp = $derived(spData.alisa || {});
  let cmdSp = $derived(spData.cmd || {});
  let scenes = $derived(data?.scenes || {});
  let sen = $derived(data?.sensors || {});
  let svc = $derived(data?.services || {});
  const VOL_CURVE = [0, 2, 4, 7, 12, 18, 27, 38, 54, 74, 100];
  function pctToVolLevel(pct) {
    const clamped = Math.min(100, Math.max(0, Number(pct) || 0));
    let best = 0;
    let bestDiff = Infinity;
    for (let i = 0; i < VOL_CURVE.length; i++) {
      const diff = Math.abs(VOL_CURVE[i] - clamped);
      if (diff < bestDiff) { bestDiff = diff; best = i; }
    }
    return best;
  }

  let al = $derived(data?.alice || {});
  let hk = $derived(data?.homekit || {});
  let musicVol = $derived(typeof data?.audio?.music_vol === "number" && data.audio.music_vol >= 0 ? data.audio.music_vol : 0);
  let volLvl = $derived(pctToVolLevel(musicVol));

  let isProjHome = $derived(String(tv.home_activity || "").includes("com.petrobot.hume"));
  let ytReady = $derived(Boolean(tv.youtube_tv_installed || tv.youtube_installed));
  let pomoSec = $derived(Number(scenes.pomodoro_remaining_sec) || 0);
  let is2022 = $derived(alSp.mode === "2022_svdf");
  let aliceRunning = $derived(svc.maind?.running === true);

  let alTh = $derived(alThDraft ?? (typeof alSp.threshold === "number" && alSp.threshold > 0 ? alSp.threshold : 0.44));
  let lonVal = $derived(lonDraft ?? (typeof cmdSp.light_on === "number" && cmdSp.light_on > 0 ? cmdSp.light_on : 0.42));
  let loffVal = $derived(loffDraft ?? (typeof cmdSp.light_off === "number" && cmdSp.light_off > 0 ? cmdSp.light_off : 0.40));
  let pdelVal = $derived(pdelDraft ?? (typeof cmdSp.playback_delta === "number" ? cmdSp.playback_delta : 0));

  let socT = $derived(Number(sen.soc_temp_c) || 0);
  let ddrT = $derived(Number(sen.ddr_temp_c) || 0);
  let la = $derived(Array.isArray(sen.load_avg) ? sen.load_avg : [0, 0, 0]);
  let memUsed = $derived((sen.mem_total_mb || 0) - (sen.mem_avail_mb || 0));
  let stData = $derived(sen.storage?.data || {});
  let stProd = $derived(sen.storage?.product || {});
  let wf = $derived(sen.wifi || {});

  function submitYtTv(event) {
    event.preventDefault();
    const q = ytTvQuery.trim();
    if (!q || busy) return;
    ytTvQuery = "";
    setBusyInput(false);
    void runAction({ action: "tv", op: "youtube_tv_play", text: q });
  }

  function submitLampa(event) {
    event.preventDefault();
    const q = lampaQuery.trim();
    if (!q || busy) return;
    lampaQuery = "";
    setBusyInput(false);
    void runAction({ action: "tv", op: "movie_search", text: q });
  }

  function submitKb(event) {
    event.preventDefault();
    const t = kbText.trim();
    if (!t || busy) return;
    kbText = "";
    setBusyInput(false);
    void runAction({ action: "remote", op: "text", text: t });
  }

  function submitCast(event) {
    event.preventDefault();
    const u = castUrl.trim();
    if (!u || busy) return;
    castUrl = "";
    setBusyInput(false);
    void runAction({ action: "tv", op: "open_url", text: u });
  }

  function sendKey(key) {
    void runAction({ action: "remote", op: "key", key });
  }
</script>

<section class="sec">
  <div class="sec-h">
    <h2>HDMI, Android TV и пульт</h2>
    <p>Запуск приложений, переключение главного лаунчера, поиск в YouTube TV, передача ссылок и D-pad пульт.</p>
  </div>
  <div class="sec-b">
    <div class={styles.subCard}>
      <div class={styles.subHead}>
        <h3>Приложения и лаунчер</h3>
        <span class={`${styles.pill} ${tv.hdmi_connected ? styles.ok : ""}`}>{tv.hdmi_connected ? "HDMI подключён" : "HDMI не подключён"}</span>
      </div>
      <div class={styles.pills}>
        <span class={`${styles.pill} ${isProjHome ? styles.acc : ""}`}>Лаунчер: {isProjHome ? "Apple TV (Hume)" : "Яндекс"}</span>
        <span class={`${styles.pill} ${tv.projectivy_installed ? styles.ok : ""}`}>Apple TV</span>
        <span class={`${styles.pill} ${tv.remote_connected ? styles.ok : ""}`}>{tv.remote_connected ? "Пульт: подключён" : "Пульт: нет"}</span>
        <span class={`${styles.pill} ${ytReady ? styles.ok : ""}`}>YouTube TV</span>
        <span class={`${styles.pill} ${tv.spotify_installed ? styles.ok : ""}`}>Spotify TV</span>
      </div>
      <div class="row">
        <button type="button" class="btn sm" disabled={busy} onclick={() => void runAction({ action: "tv", op: "cec_power_on" })}>ТВ Вкл</button>
        <button type="button" class="btn sm" disabled={busy} onclick={() => void runAction({ action: "tv", op: "cec_power_off" })}>ТВ Выкл</button>
        <button type="button" class="btn sm" disabled={busy} onclick={() => void runAction({ action: "tv", op: "cec_hdmi_station" })}>HDMI 1 · Станция</button>
        <button type="button" class="btn sm" disabled={busy} onclick={() => void runAction({ action: "tv", op: "cec_hdmi_ps" })}>HDMI 2 · PlayStation</button>
        <button type="button" class="btn sm" disabled={busy} onclick={() => void runAction({ action: "tv", op: "cec_vol_down" })}>ТВ -</button>
        <button type="button" class="btn sm" disabled={busy} onclick={() => void runAction({ action: "tv", op: "cec_mute" })}>ТВ Mute</button>
        <button type="button" class="btn sm" disabled={busy} onclick={() => void runAction({ action: "tv", op: "cec_vol_up" })}>ТВ +</button>
      </div>
      <div class="row">
        <button type="button" class="btn sm" disabled={busy || !tv.projectivy_installed} onclick={() => void runAction({ action: "tv", op: "launch_home" })}>Apple TV</button>
        <button type="button" class="btn sm" disabled={busy || !ytReady} onclick={() => void runAction({ action: "tv", op: "launch_youtube_tv" })}>YouTube TV</button>
        <button type="button" class="btn sm" disabled={busy} onclick={() => void runAction({ action: "tv", op: "launch_lampa" })}>LAMPA</button>
        <button type="button" class="btn sm" disabled={busy || !tv.spotify_installed} onclick={() => void runAction({ action: "tv", op: "launch_spotify" })}>Spotify</button>
        <button type="button" class="btn sm" disabled={busy} onclick={() => void runAction({ action: "tv", op: "launch_yandex" })}>Экран Яндекса</button>
        <button type="button" class="btn sm" disabled={busy} onclick={() => void runAction({ action: "tv", op: "launch_screensaver" })}>Заставка</button>
        <button
          type="button"
          class="btn sm"
          disabled={busy || !tv.projectivy_installed}
          onclick={() => void runAction({ action: "tv", op: isProjHome ? "set_home_yandex" : "set_home_tvos" })}
        >{isProjHome ? "Вернуть лаунчер Яндекса" : "Сделать Apple TV главным"}</button>
      </div>

      <form class={styles.cmdRow} onsubmit={submitLampa}>
        <input
          type="text"
          maxlength="160"
          placeholder="Найти фильм или сериал в LAMPA (напр. Интерстеллар)…"
          aria-label="Поиск фильма в LAMPA"
          bind:value={lampaQuery}
          disabled={busy}
          onfocus={() => setBusyInput(true)}
          onblur={() => setBusyInput(false)}
        />
        <button type="submit" class="btn sm primary" disabled={busy || !lampaQuery.trim()}>В LAMPA</button>
      </form>

      <form class={styles.cmdRow} onsubmit={submitYtTv}>
        <input
          type="text"
          maxlength="160"
          placeholder="Найти и открыть видео в YouTube TV…"
          aria-label="Поиск в YouTube TV"
          bind:value={ytTvQuery}
          disabled={busy}
          onfocus={() => setBusyInput(true)}
          onblur={() => setBusyInput(false)}
        />
        <button type="submit" class="btn sm primary" disabled={busy || !ytTvQuery.trim()}>На ТВ</button>
      </form>

      <form class={styles.cmdRow} onsubmit={submitCast}>
        <input
          type="text"
          maxlength="400"
          placeholder="Открыть ссылку на ТВ (YouTube, Spotify, видео, magnet)…"
          aria-label="Ссылка для открытия на ТВ"
          bind:value={castUrl}
          disabled={busy}
          onfocus={() => setBusyInput(true)}
          onblur={() => setBusyInput(false)}
        />
        <button type="submit" class="btn sm" disabled={busy || !castUrl.trim()}>Открыть URL</button>
      </form>
    </div>

    <div class={styles.subCard}>
      <div class={styles.subHead}>
        <h3>Пульт ТВ и клавиатура</h3>
        <span class="meta">Навигация и ввод текста</span>
      </div>
      <div class={styles.remoteCols}>
        <div class={styles.dpadWrap}>
          <span class={styles.dpadSpacer}></span>
          <button type="button" class={styles.dpadBtn} disabled={busy} onclick={() => sendKey("up")} aria-label="Вверх">▲</button>
          <span class={styles.dpadSpacer}></span>
          <button type="button" class={styles.dpadBtn} disabled={busy} onclick={() => sendKey("left")} aria-label="Влево">◀</button>
          <button type="button" class={`${styles.dpadBtn} ${styles.okBtn}`} disabled={busy} onclick={() => sendKey("ok")}>OK</button>
          <button type="button" class={styles.dpadBtn} disabled={busy} onclick={() => sendKey("right")} aria-label="Вправо">▶</button>
          <span class={styles.dpadSpacer}></span>
          <button type="button" class={styles.dpadBtn} disabled={busy} onclick={() => sendKey("down")} aria-label="Вниз">▼</button>
          <span class={styles.dpadSpacer}></span>
        </div>
        <div class="stack">
          <div class="row">
            <button type="button" class="btn sm" disabled={busy} onclick={() => sendKey("back")}>← Назад</button>
            <button type="button" class="btn sm" disabled={busy} onclick={() => sendKey("home")}>⌂ Домой</button>
            <button type="button" class="btn sm" disabled={busy} onclick={() => sendKey("menu")}>≡ Меню</button>
          </div>
          <div class="row">
            <button type="button" class="btn sm" disabled={busy} onclick={() => sendKey("vol_down")}>Громк. -</button>
            <button type="button" class="btn sm" disabled={busy} onclick={() => sendKey("mute")}>Без звука</button>
            <button type="button" class="btn sm" disabled={busy} onclick={() => sendKey("vol_up")}>Громк. +</button>
            <button type="button" class="btn sm" disabled={busy} onclick={() => sendKey("play_pause")}>⏯ Пауза</button>
          </div>
          <div class={styles.chips}>
            <span class="meta">Уровень ({volLvl}/10):</span>
            {#each VOL_CURVE as pct, lvl}
              <button
                type="button"
                class={styles.chipBtn}
                aria-pressed={volLvl === lvl}
                disabled={busy}
                onclick={() => void runAction({ action: "volume", stream: "music", value: pct })}
              >{lvl}</button>
            {/each}
          </div>
        </div>
      </div>
      <form class={styles.cmdRow} onsubmit={submitKb}>
        <input
          type="text"
          maxlength="160"
          placeholder="Клавиатура ТВ: отправить текст в поле поиска…"
          aria-label="Текст для клавиатуры ТВ"
          bind:value={kbText}
          disabled={busy}
          onfocus={() => setBusyInput(true)}
          onblur={() => setBusyInput(false)}
        />
        <button type="submit" class="btn sm" disabled={busy || !kbText.trim()}>Набрать</button>
      </form>
    </div>
  </div>
</section>

<section class="sec">
  <div class="sec-h">
    <h2>Споттеры и сценарии</h2>
    <p>Модель активации «Алиса», офлайн-распознавание быстрых команд 2024 и сценарии комнаты.</p>
  </div>
  <div class="sec-b">
    <div class={styles.subCard}>
      <div class={styles.subHead}>
        <h3>Сценарии комнаты</h3>
        <span class={`${styles.pill} ${pomoSec > 0 ? styles.acc : ""}`}>{pomoSec > 0 ? `Помодоро ${Math.ceil(pomoSec / 60)} мин` : "Готово"}</span>
      </div>
      <div class="row">
        {#each [["cinema", "Кино"], ["gaming", "Режим игры"], ["gaming_off", "Стоп игры"], ["sleep", "Сон"], ["morning", "Утро"], ["work", "Фокус"], ["pomodoro", "Помодоро 25м"], ["weather", "Погода"]] as [scId, scLbl]}
          <button type="button" class="btn sm" disabled={busy} onclick={() => void runAction({ action: "scene", op: scId })}>{scLbl}</button>
        {/each}
      </div>
    </div>

    {#if aliceRunning || cmdSp.running}
      <div class="grid g2">
        {#if aliceRunning}
          <div class={styles.subCard}>
            <div class={styles.subHead}>
              <h3>Споттер «Алиса»</h3>
              <span class={`${styles.pill} ${is2022 ? styles.ok : styles.warn}`}>{is2022 ? "2022 SVDF" : "2019 Стоковый"}</span>
            </div>
            <p class="note">{alSp.version || "—"} · Порог: {Number(alSp.threshold || 0).toFixed(2)} (sub {Number(alSp.subthreshold || 0).toFixed(2)})</p>
            <div class={styles.sliderHdr}>
              <span>Чувствительность (ниже = чутче)</span>
              <strong>{alTh.toFixed(2)}</strong>
            </div>
            <input
              type="range"
              min="0.30"
              max="0.75"
              step="0.01"
              value={alTh}
              disabled={busy || !is2022}
              aria-label="Порог срабатывания споттера Алиса"
              onpointerdown={() => setBusyInput(true)}
              oninput={(e) => { alThDraft = e.currentTarget.valueAsNumber; }}
              onchange={() => setBusyInput(false)}
              onpointercancel={() => setBusyInput(false)}
            />
            <div class="row">
              {#if is2022}
                <button
                  type="button"
                  class="btn sm"
                  disabled={busy}
                  onclick={() => {
                    const v = Number(alTh.toFixed(2));
                    alThDraft = null;
                    setBusyInput(false);
                    void runAction({ action: "spotter_alisa", op: "set_threshold", threshold: v }, `Обновить порог Алисы на ${v.toFixed(2)}? yiod перезапустится на ~4 с.`);
                  }}
                >Применить порог</button>
                <button
                  type="button"
                  class="btn sm"
                  disabled={busy}
                  onclick={() => void runAction({ action: "spotter_alisa", op: "use_stock" }, "Вернуть стоковый споттер 2019? yiod перезапустится.")}
                >Откат на 2019</button>
              {:else}
                <button type="button" class="btn sm" disabled={busy} onclick={() => void runAction({ action: "spotter_alisa", op: "use_2022" })}>Включить 2022 SVDF</button>
              {/if}
            </div>
          </div>
        {/if}

        {#if aliceRunning || cmdSp.running}
          <div class={styles.subCard}>
            <div class={styles.subHead}>
              <h3>Командный споттер 2024</h3>
              <span class={`${styles.pill} ${cmdSp.running ? (cmdSp.enabled !== false ? styles.ok : styles.warn) : styles.bad}`}>
                {cmdSp.running ? (cmdSp.enabled !== false ? "Слушает :9876" : "Пауза") : "Остановлен"}
              </span>
            </div>
            <div class={styles.sliderHdr}><span>«Включи свет»</span><strong>{lonVal.toFixed(2)}</strong></div>
            <input
              type="range" min="0.25" max="0.75" step="0.01" value={lonVal} disabled={busy}
              onpointerdown={() => setBusyInput(true)}
              oninput={(e) => { lonDraft = e.currentTarget.valueAsNumber; }}
              onchange={() => setBusyInput(false)}
              onpointercancel={() => setBusyInput(false)}
            />
            <div class={styles.sliderHdr}><span>«Выключи свет»</span><strong>{loffVal.toFixed(2)}</strong></div>
            <input
              type="range" min="0.25" max="0.75" step="0.01" value={loffVal} disabled={busy}
              onpointerdown={() => setBusyInput(true)}
              oninput={(e) => { loffDraft = e.currentTarget.valueAsNumber; }}
              onchange={() => setBusyInput(false)}
              onpointercancel={() => setBusyInput(false)}
            />
            <div class={styles.sliderHdr}><span>Плеер (смещение)</span><strong>{pdelVal >= 0 ? `+${pdelVal.toFixed(2)}` : pdelVal.toFixed(2)}</strong></div>
            <input
              type="range" min="-0.20" max="0.15" step="0.01" value={pdelVal} disabled={busy}
              onpointerdown={() => setBusyInput(true)}
              oninput={(e) => { pdelDraft = e.currentTarget.valueAsNumber; }}
              onchange={() => setBusyInput(false)}
              onpointercancel={() => setBusyInput(false)}
            />
            <div class="row">
              <button
                type="button"
                class="btn sm"
                disabled={busy}
                onclick={() => {
                  const payload = {
                    action: "spotter_cmd",
                    op: "set_thresholds",
                    enabled: true,
                    light_on: Number(lonVal.toFixed(2)),
                    light_off: Number(loffVal.toFixed(2)),
                    playback_delta: Number(pdelVal.toFixed(2)),
                  };
                  lonDraft = null; loffDraft = null; pdelDraft = null;
                  setBusyInput(false);
                  void runAction(payload);
                }}
              >Сохранить пороги</button>
              <button
                type="button"
                class="btn sm"
                disabled={busy}
                onclick={() => void runAction({ action: "spotter_cmd", op: cmdSp.running ? "stop" : "start" })}
              >{cmdSp.running ? "Остановить" : "Запустить"}</button>
            </div>
          </div>
        {/if}
      </div>
    {/if}

    {#if Array.isArray(cmdSp.recent_hits) && cmdSp.recent_hits.length}
      <div class={styles.subCard}>
        <div class={styles.subHead}>
          <h3>Лента распознаваний команд</h3>
          <span class="meta">Последние {cmdSp.recent_hits.length}</span>
        </div>
        <div class={styles.scrollList}>
          {#each cmdSp.recent_hits as h}
            <div class={styles.eventRow}>
              <time>{h.time ? h.time.slice(11, 19) : "—"}</time>
              <span>«{h.label}» → {h.dispatch}{h.target && h.target !== "alice" ? ` [${h.target}]` : ""} ({typeof h.score === "number" ? h.score.toFixed(2) : "—"})</span>
            </div>
          {/each}
        </div>
      </div>
    {/if}
  </div>
</section>

<section class="sec">
  <div class="sec-h">
    <h2>Датчики и система</h2>
    <p>Телеметрия железа Станции Макс, службы, события yiod, статус HomeKit и перезапуск демонов.</p>
  </div>
  <div class="sec-b">
    <div class={styles.sensors}>
      <div class={styles.sensorTile}>
        <small>Температура SoC</small>
        <strong>{socT.toFixed(1)} °C</strong>
        <progress class="bar" value={Math.min(100, (socT / 95) * 100)} max="100"></progress>
        <small>{socT < 60 ? "Норма" : socT < 75 ? "Тёплый" : "Горячий"}</small>
      </div>
      <div class={styles.sensorTile}>
        <small>Температура DDR</small>
        <strong>{ddrT.toFixed(1)} °C</strong>
        <progress class="bar" value={Math.min(100, (ddrT / 95) * 100)} max="100"></progress>
        <small>{ddrT < 60 ? "Норма" : ddrT < 75 ? "Тёплая" : "Горячая"}</small>
      </div>
      <div class={styles.sensorTile}>
        <small>CPU и нагрузка</small>
        <strong>{sen.cpu_freq_mhz || 0} МГц</strong>
        <progress class="bar" value={Math.min(100, ((Number(la[0]) || 0) / 4) * 100)} max="100"></progress>
        <small>Load {Number(la[0] || 0).toFixed(2)} · {Number(la[1] || 0).toFixed(2)}</small>
      </div>
      <div class={styles.sensorTile}>
        <small>Оперативная память</small>
        <strong>{sen.mem_used_pct || 0}%</strong>
        <progress class="bar" value={sen.mem_used_pct || 0} max="100"></progress>
        <small>{memUsed} / {sen.mem_total_mb || 0} МБ</small>
      </div>
      <div class={styles.sensorTile}>
        <small>Раздел /data</small>
        <strong>{stData.used_pct || 0}%</strong>
        <progress class="bar" value={stData.used_pct || 0} max="100"></progress>
        <small>{stData.used_mb || 0} / {stData.total_mb || 0} МБ (product {stProd.used_pct || 0}%)</small>
      </div>
      <div class={styles.sensorTile}>
        <small>Wi-Fi · {wf.ssid || "—"}</small>
        <strong>{Number(wf.rssi_dbm) || -90} дБм</strong>
        <progress class="bar" value={Math.max(0, Math.min(100, ((Number(wf.rssi_dbm) || -90) + 95) * 2))} max="100"></progress>
        <small>{wf.link_speed_mbps || 0} Мбит/с · {wf.freq_mhz || 0} МГц</small>
      </div>
    </div>

    <div class={styles.pills}>
      <span class={`${styles.pill} ${svc.ssh?.running ? styles.ok : styles.bad}`}>SSH :2222</span>
      <span class={`${styles.pill} ${svc.adb?.running ? styles.ok : styles.warn}`}>ADB :5555</span>
      <span class={`${styles.pill} ${styles.ok}`}>
        {aliceRunning ? `maind ${svc.maind?.count ?? 0}` : "Без Алисы"}
      </span>
      <span class={`${styles.pill} ${sen.mic_in_state === "RUNNING" ? styles.ok : styles.warn}`}>Микр: {sen.mic_in_state || "—"}</span>
      <span class={`${styles.pill} ${sen.audio_out_state === "RUNNING" ? styles.acc : ""}`}>PCM: {sen.audio_out_state || "—"}</span>
      <span class={`${styles.pill} ${hk.running ? styles.ok : ""}`}>{hk.running ? "HomeKit :51826" : "HomeKit выкл"}</span>
    </div>

    {#if Array.isArray(al.recent_events) && al.recent_events.length}
      <div class={styles.subCard}>
        <div class={styles.subHead}>
          <h3>События Алисы</h3>
          <span class="meta">yiod.log</span>
        </div>
        <div class={styles.scrollList}>
          {#each al.recent_events as ev}
            <div class={styles.eventRow}>
              <time>{ev.time ? ev.time.slice(11, 19) : "—"}</time>
              <span>{ev.text || ""}</span>
            </div>
          {/each}
        </div>
      </div>
    {/if}

    <div class="row">
      {#if aliceRunning}
        <button
          type="button"
          class="btn sm"
          disabled={busy}
          onclick={() => void runAction({ action: "restart_yiod" }, "Перезапустить голосовой демон yiod? (~4 секунды, AirPlay и Spotify не прервутся)")}
        >Перезапустить yiod</button>
      {/if}
      <button
        type="button"
        class="btn sm danger"
        disabled={busy}
        onclick={() => void runAction({ action: "reboot" }, "Перезагрузить Станцию Макс? (~3 минуты до полного поднятия)")}
      >Перезагрузить станцию</button>
    </div>
  </div>
</section>
