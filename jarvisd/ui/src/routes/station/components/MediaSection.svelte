<script>
  import styles from "./Station.module.css";

  let { data, busy, runAction, setBusyInput } = $props();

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

  let ytQuery = $state("");
  let spQuery = $state("");
  let musicDraft = $state(null);
  let voiceDraft = $state(null);

  let aud = $derived(data?.audio || {});
  let yt = $derived(data?.ytmusic || {});
  let ytBr = $derived(data?.ytbridge || {});
  let sp = $derived(data?.services?.spotify || {});
  let spTv = $derived(data?.spotify_tv || {});
  let ap = $derived(data?.services?.airplay || {});
  let dk = $derived(data?.services?.airplay_duck || {});
  let gw = $derived(data?.gateway || {});

  let musicVol = $derived(musicDraft ?? (typeof aud.music_vol === "number" && aud.music_vol >= 0 ? aud.music_vol : 0));
  let volLvl = $derived(pctToVolLevel(musicVol));
  let voiceVol = $derived(voiceDraft ?? (typeof aud.voice_vol === "number" && aud.voice_vol >= 0 ? aud.voice_vol : 0));
  let ytQueue = $derived(Array.isArray(yt.queue) ? yt.queue : []);
  let sleepMins = $derived(Number(yt.sleep_remaining_sec) > 0 ? Math.ceil(Number(yt.sleep_remaining_sec) / 60) : 0);
  let fbOn = $derived(yt.auto_fallback !== false);

  function submitYt(event) {
    event.preventDefault();
    const q = ytQuery.trim();
    if (!q || busy) return;
    ytQuery = "";
    setBusyInput(false);
    void runAction({ action: "ytmusic", op: "play", text: q });
  }

  function submitSpTrack(event) {
    event.preventDefault();
    const q = spQuery.trim();
    if (!q || busy) return;
    spQuery = "";
    setBusyInput(false);
    void runAction({ action: "spotify", op: "play_track", text: q });
  }
</script>

<section class="sec">
  <div class="sec-h">
    <h2>Звук и плееры</h2>
    <p>Раздельная громкость музыки и голоса, YouTube Music без подписки, Spotify TV / Connect, AirPlay 2 и приглушение под речь.</p>
  </div>
  <div class="sec-b">
    <div class={styles.subCard}>
      <div class={styles.subHead}>
        <h3>Раздельная громкость</h3>
        <span class="meta">Музыка и голос Алисы раздельно</span>
      </div>
      <div class="grid g2">
        <div class="stack">
          <div class={styles.sliderHdr}>
            <span>Музыка / AirPlay</span>
            <strong>{volLvl} / 10 ({musicVol}%)</strong>
          </div>
          <input
            type="range"
            min="0"
            max="100"
            step="1"
            value={musicVol}
            disabled={busy}
            aria-label="Громкость музыки"
            onpointerdown={() => setBusyInput(true)}
            oninput={(e) => { musicDraft = e.currentTarget.valueAsNumber; }}
            onchange={(e) => {
              const v = e.currentTarget.valueAsNumber;
              musicDraft = null;
              setBusyInput(false);
              void runAction({ action: "volume", stream: "music", value: v });
            }}
            onpointercancel={() => { musicDraft = null; setBusyInput(false); }}
          />
          <div class={styles.chips}>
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

        <div class="stack">
          <div class={styles.sliderHdr}>
            <span>Голос Алисы</span>
            <strong>{voiceVol}%</strong>
          </div>
          <input
            type="range"
            min="0"
            max="100"
            step="1"
            value={voiceVol}
            disabled={busy}
            aria-label="Громкость голоса Алисы"
            onpointerdown={() => setBusyInput(true)}
            oninput={(e) => { voiceDraft = e.currentTarget.valueAsNumber; }}
            onchange={(e) => {
              const v = e.currentTarget.valueAsNumber;
              voiceDraft = null;
              setBusyInput(false);
              void runAction({ action: "volume", stream: "voice", value: v });
            }}
            onpointercancel={() => { voiceDraft = null; setBusyInput(false); }}
          />
          <div class={styles.chips}>
            {#each [25, 50, 75, 100] as pct}
              <button
                type="button"
                class={styles.chipBtn}
                aria-pressed={Math.abs(voiceVol - pct) <= 3}
                disabled={busy}
                onclick={() => void runAction({ action: "volume", stream: "voice", value: pct })}
              >{pct}%</button>
            {/each}
          </div>
        </div>
      </div>
    </div>

    <div class={styles.subCard}>
      <div class={styles.subHead}>
        <h3>YouTube Music (без подписки)</h3>
        <span class={`${styles.pill} ${yt.playing ? styles.acc : ytBr.running === false ? styles.bad : styles.ok}`}>
          {yt.playing ? "Играет" : ytBr.running === false ? "Сервис выкл" : "Готов"}
        </span>
      </div>
      <form class={styles.cmdRow} onsubmit={submitYt}>
        <input
          type="text"
          maxlength="160"
          placeholder="Трек или исполнитель (играет без логина через VPN)…"
          aria-label="Поиск трека в YouTube Music"
          bind:value={ytQuery}
          disabled={busy}
          onfocus={() => setBusyInput(true)}
          onblur={() => setBusyInput(false)}
        />
        <button type="submit" class="btn sm primary" disabled={busy || !ytQuery.trim()}>Включить</button>
      </form>
      {#if yt.playing || yt.title || yt.last_error}
        <p class="note">
          {#if yt.playing}
            Сейчас: <b>{yt.title || "—"}</b>{yt.artist ? ` — ${yt.artist}` : ""} ({(yt.queue_idx || 0) + 1}/{yt.queue_len || 1}, {yt.source || "yt"})
          {:else if yt.last_error}
            Ошибка: {yt.last_error}
          {:else}
            Последний трек: {yt.title || "—"}
          {/if}
        </p>
      {/if}
      <div class="row">
        <button type="button" class="btn sm" disabled={busy || !yt.queue_len} onclick={() => void runAction({ action: "ytmusic", op: "prev" })}>◀ Назад</button>
        <button type="button" class="btn sm" disabled={busy || !yt.playing} onclick={() => void runAction({ action: "ytmusic", op: "stop" })}>⏹ Стоп</button>
        <button type="button" class="btn sm" disabled={busy || !yt.queue_len} onclick={() => void runAction({ action: "ytmusic", op: "next" })}>Вперёд ▶</button>
        <button
          type="button"
          class={styles.chipBtn}
          aria-pressed={fbOn}
          disabled={busy}
          onclick={() => void runAction({ action: "ytmusic", op: "toggle_fallback", enabled: !fbOn })}
        >Авто-подхват: {fbOn ? "ВКЛ" : "ВЫКЛ"}</button>
      </div>
      <div class={styles.chips}>
        <span class="meta">{sleepMins > 0 ? `Таймер сна: ${sleepMins} мин` : "Таймер сна: выкл"}</span>
        {#each [[15, "15м"], [30, "30м"], [60, "60м"], [0, "Сброс"]] as [mins, lbl]}
          <button
            type="button"
            class={styles.chipBtn}
            disabled={busy}
            onclick={() => void runAction({ action: "ytmusic", op: "sleep", minutes: mins })}
          >{lbl}</button>
        {/each}
      </div>
      {#if ytQueue.length > 1}
        <div class={styles.scrollList}>
          {#each ytQueue.slice(0, 12) as tr, qi}
            <button
              type="button"
              class={styles.listRowBtn}
              aria-pressed={qi === yt.queue_idx}
              disabled={busy}
              onclick={() => void runAction({ action: "ytmusic", op: "play_idx", index: qi })}
            >{qi === yt.queue_idx ? "▶ " : `${qi + 1}. `}{tr.title || "—"}{tr.artist ? ` — ${tr.artist}` : ""}</button>
          {/each}
        </div>
      {/if}
    </div>

    <div class="grid g2">
      <div class={styles.subCard}>
        <div class={styles.subHead}>
          <h3>Spotify TV и Connect</h3>
          <span class={`${styles.pill} ${spTv.playing ? styles.ok : sp.running && sp.port_4070 ? styles.ok : sp.sink_running ? styles.warn : ""}`}>
            {spTv.playing ? "Играет" : sp.running && sp.port_4070 ? "Слушает :4070" : sp.sink_running ? "Только sink" : "Остановлен"}
          </span>
        </div>
        <p class="note">
          {spTv.title ? (spTv.artist ? `${spTv.title} — ${spTv.artist}` : spTv.title) : `librespot: ${sp.librespot_running ? "да" : "нет"} · FFT: ${sp.viz_loaded ? "активно" : "нет"}`}
        </p>
        <div class="row">
          {#each [["dj", "DJ"], ["prev", "◀"], ["play_pause", "⏯"], ["next", "▶"], ["like", "❤"]] as [op, lbl]}
            <button type="button" class="btn sm" disabled={busy} onclick={() => void runAction({ action: "spotify", op })}>{lbl}</button>
          {/each}
        </div>
        <form class={styles.cmdRow} onsubmit={submitSpTrack}>
          <input
            type="text"
            maxlength="140"
            placeholder="Найти и включить трек в Spotify…"
            aria-label="Трек для Spotify"
            bind:value={spQuery}
            disabled={busy}
            onfocus={() => setBusyInput(true)}
            onblur={() => setBusyInput(false)}
          />
          <button type="submit" class="btn sm" disabled={busy || !spQuery.trim()}>Найти</button>
        </form>
        <div class="row">
          {#if !sp.running}
            <button type="button" class="btn sm" disabled={busy} onclick={() => void runAction({ action: "spotify", op: "start" })}>Запустить службу</button>
          {:else}
            <button type="button" class="btn sm" disabled={busy} onclick={() => void runAction({ action: "spotify", op: "restart" })}>Перезапустить</button>
            <button type="button" class="btn sm danger" disabled={busy} onclick={() => void runAction({ action: "spotify", op: "stop" })}>Остановить</button>
          {/if}
        </div>
      </div>

      <div class="stack">
        <div class={styles.subCard}>
          <div class={styles.subHead}>
            <h3>AirPlay 2</h3>
            <span class={`${styles.pill} ${ap.running ? styles.ok : styles.bad}`}>{ap.running ? "Работает :7000" : "Остановлен"}</span>
          </div>
          <p class="note">Модель: {ap.model_label || "—"} ({ap.model_id || "—"}) · Фаза: {ap.phase || "—"}</p>
          <div class="row">
            {#each [["prev", "◀"], ["play", "▶"], ["pause", "⏸"], ["next", "▶▶"]] as [mOp, mLbl]}
              <button type="button" class="btn sm" disabled={busy} onclick={() => void runAction({ action: "media", op: mOp })}>{mLbl}</button>
            {/each}
            <button type="button" class="btn sm" disabled={busy} onclick={() => void runAction({ action: "airplay", op: "revive" })}>Перезапустить</button>
            <button
              type="button"
              class="btn sm danger"
              disabled={busy || !ap.running}
              onclick={() => void runAction({ action: "airplay", op: "stop" }, "Остановить AirPlay 2? Текущее воспроизведение прервётся.")}
            >Стоп</button>
          </div>
        </div>

        <div class={styles.subCard}>
          <div class={styles.subHead}>
            <h3>Приглушение и шлюз</h3>
            <span class={`${styles.pill} ${dk.ducking_now ? styles.acc : dk.running ? styles.ok : ""}`}>
              {dk.ducking_now ? "Приглушает" : dk.running ? "Следит за речью" : "Выключено"}
            </span>
          </div>
          <p class="note">eQuasar Umbrel: {gw.running ? "работает" : "выкл"} ({gw.ip || "192.168.1.61"}){gw.ota_blocked ? " · OTA блок" : ""}</p>
          <div class="row">
            <button
              type="button"
              class="btn sm"
              disabled={busy}
              onclick={() => void runAction({ action: "duck", op: dk.running ? "stop" : "start" })}
            >{dk.running ? "Выключить приглушение" : "Включить приглушение"}</button>
            <button type="button" class="btn sm" disabled={busy || !dk.running} onclick={() => void runAction({ action: "duck", op: "test" })}>Тест 3 с</button>
          </div>
        </div>
      </div>
    </div>
  </div>
</section>
