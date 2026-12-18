<script>
  import { api, toast } from "#helpers/core.js";
  import { S, reload } from "#state/panelState.js";
  import styles from "./Station.module.css";

  const PATTERNS = {
    thinking: "Думает",
    speaking: "Говорит",
    "activate-alisa": "Активация",
    "alisa-07": "Волна",
    bluetooth_playing: "Bluetooth",
    timer: "Таймер",
    volume: "Громкость",
    sleep: "Сон",
    "budilnik-12": "Будильник",
    error: "Ошибка",
    mute_mics: "Микр. выкл",
  };

  const SWATCHES = [
    ["Алиса", [139, 92, 246], styles.swViolet],
    ["Циан", [56, 189, 248], styles.swCyan],
    ["Изумруд", [52, 211, 153], styles.swEmerald],
    ["Янтарь", [251, 191, 36], styles.swAmber],
    ["Рубин", [251, 113, 133], styles.swRose],
    ["Белый", [255, 255, 255], styles.swWhite],
  ];

  const FACES = [
    ["classic", "Классика"],
    ["mochi", "Mochi"],
    ["bubu", "Bubu"],
    ["niko", "Niko"],
    ["lumi", "Lumi"],
    ["nova", "Nova"],
    ["orbit", "Orbit"],
    ["retro", "Retro"],
    ["aura", "Aura"],
  ];

  const FACE_MOODS = [
    ["neutral", "Нейтральная"],
    ["joy", "Радость"],
    ["surprise", "Удивление"],
    ["empathy", "Сочувствие"],
    ["anger", "Злость"],
  ];

  const RING_PATTERNS = [
    ["spectrum", "Спектр"],
    ["pulse", "Пульсация"],
    ["comet", "Комета"],
    ["dual_wave", "Две волны"],
    ["ambient", "Фоновый свет"],
  ];

  const GIF_PRESETS = [
    ["fire", "Огонь"],
    ["matrix", "Матрица"],
    ["cat", "Кот"],
    ["space", "Космос"],
    ["heart", "Сердце"],
    ["eq", "Эквалайзер"],
    ["eyes", "Киберглаза"],
    ["wave", "Волна"],
    ["gamepad", "Геймпад"],
  ];

  const faceThumbs = import.meta.glob("./max-faces/*.png", { eager: true, import: "default", query: "?url" });

  let { data, busy, runAction, setBusyInput } = $props();

  let gifError = $state("");

  let matrixTextDraft = $state(null);
  let infoTextDraft = $state("");
  let alertText = $state("");
  let alertSound = $state("chime");
  let ringColorHex = $state("#8b5cf6");
  let brightnessDraft = $state(null);
  let nightBrightDraft = $state(null);
  let jarvisLedEnabled = $state(!!S.settings?.led?.enabled);
  let savingJarvisLed = $state(false);

  let ring = $derived(data?.ring || {});
  let mx = $derived(data?.matrix || {});
  let matrixText = $derived(matrixTextDraft ?? (mx.text || "АЛИСА"));
  let brightness = $derived(brightnessDraft ?? (typeof mx.brightness === "number" && mx.brightness >= 16 ? mx.brightness : 180));
  let nightBright = $derived(nightBrightDraft ?? (typeof mx.night_brightness === "number" && mx.night_brightness >= 16 ? mx.night_brightness : 48));
  let tickOn = $derived(mx.track_ticker !== false);
  let nightOn = $derived(!!mx.night_enabled);
  let nightRingOn = $derived(mx.night_ring_off !== false);
  let jarvisFaceOn = $derived(mx.jarvis_face !== false);
  let faceSkin = $derived(mx.face_skin || "classic");
  let srcName = $derived(mx.audio_source === "airplay" ? "AirPlay играет" : mx.audio_source === "spotify" ? "Spotify играет" : "Тишина");

  async function toggleJarvisLed(event) {
    const input = event.currentTarget;
    const next = input.checked;
    input.checked = jarvisLedEnabled;
    if (savingJarvisLed) return;
    savingJarvisLed = true;
    try {
      await api("PUT", "/api/settings", { led: { enabled: next } });
      jarvisLedEnabled = next;
      await reload();
      toast(next ? "Подсветка Джарвиса включена" : "Подсветка Джарвиса выключена");
    } catch (error) {
      toast(error.message, true);
    } finally {
      savingJarvisLed = false;
    }
  }

  function applyCustomHex() {
    const clean = ringColorHex.replace("#", "");
    const num = Number.parseInt(clean, 16) || 0;
    void runAction({ action: "led", op: "color", r: (num >> 16) & 255, g: (num >> 8) & 255, b: num & 255 });
  }

  function submitMatrixText(event) {
    event.preventDefault();
    const txt = matrixText.trim();
    if (!txt || busy) return;
    matrixTextDraft = null;
    setBusyInput(false);
    void runAction({ action: "matrix", op: "set", mode: "text", text: txt });
  }

  function submitInfoText(event) {
    event.preventDefault();
    const txt = infoTextDraft.trim();
    if (!txt || busy) return;
    infoTextDraft = "";
    setBusyInput(false);
    void runAction({ action: "matrix", op: "info_set", text: txt });
  }

  function submitAlert(event) {
    event.preventDefault();
    const txt = alertText.trim();
    if (!txt || busy) return;
    alertText = "";
    setBusyInput(false);
    void runAction({ action: "alert", text: txt, duration: 10, ring_color: "38bdf8", sound: alertSound });
  }

  async function handleGifUpload(event) {
    const input = event.currentTarget;
    const file = input.files?.[0];
    gifError = "";
    if (!file) return;
    if (file.size > 65536) {
      gifError = "Файл больше 64 КБ — сожми GIF до 25×16";
      input.value = "";
      return;
    }
    try {
      const dataUrl = await new Promise((resolve, reject) => {
        const reader = new FileReader();
        reader.onload = () => resolve(String(reader.result || ""));
        reader.onerror = () => reject(new Error("Не удалось прочитать файл"));
        reader.readAsDataURL(file);
      });
      await runAction({ action: "matrix", op: "gif_upload", text: dataUrl });
    } catch (e) {
      gifError = String(e?.message || e);
    } finally {
      input.value = "";
    }
  }
</script>

<section class="sec">
  <div class="sec-h">
    <h2>Кольцо и LED-матрица</h2>
    <p>Единое управление подсветкой Станции Макс без конфликтов: во время диалога Джарвис берёт приоритет, в покое работают матрица 25×16 и цветомузыка.</p>
  </div>
  <div class="sec-b">
    <div class={styles.subCard}>
      <div class={styles.subHead}>
        <h3>Кольцо (72 LED) и приоритет Джарвиса</h3>
        <a class="btn sm ghost" href="/speaker">Цвета Джарвиса →</a>
      </div>

      <div class="row">
        <label class="sw">
          <input type="checkbox" checked={jarvisLedEnabled} disabled={savingJarvisLed} onchange={toggleJarvisLed} />
          <span class="tr"></span>
          <span>Анимации кольца и матрицы при диалоге с Джарвисом</span>
        </label>
      </div>

      <div class={styles.chips}>
        <button
          type="button"
          class={styles.chipBtn}
          aria-pressed={mx.ring_viz !== false}
          disabled={busy}
          onclick={() => void runAction({ action: "matrix", op: "set", ring_viz: mx.ring_viz === false })}
        >Цветомузыка кольца под музыку: {mx.ring_viz !== false ? "ВКЛ" : "ВЫКЛ"}</button>
      </div>

      <div class={styles.chips}>
        <span class="meta">Тема:</span>
        {#each [["cyan_pink", "Циан-Розовый"], ["fire", "Огонь"], ["neon", "Неон"], ["rainbow", "Радуга"], ["ocean", "Океан"], ["mono", "Свой цвет"]] as [thId, thLbl]}
          <button
            type="button"
            class={styles.chipBtn}
            aria-pressed={(mx.ring_theme || "cyan_pink") === thId}
            disabled={busy}
            onclick={() => void runAction({ action: "matrix", op: "set", ring_theme: thId })}
          >{thLbl}</button>
        {/each}
      </div>

      <div class={styles.chips}>
        <span class="meta">Эффект музыки:</span>
        {#each RING_PATTERNS as [pId, pLbl] (pId)}
          <button
            type="button"
            class={styles.chipBtn}
            aria-pressed={(mx.ring_pattern || "spectrum") === pId}
            disabled={busy}
            onclick={() => void runAction({ action: "matrix", op: "set", ring_pattern: pId })}
          >{pLbl}</button>
        {/each}
      </div>

      <div class={styles.colorRow}>
        {#each SWATCHES as [label, rgb, cls]}
          <button
            type="button"
            class={styles.chipBtn}
            disabled={busy}
            onclick={() => void runAction({ action: "led", op: "color", r: rgb[0], g: rgb[1], b: rgb[2] })}
          ><span class={`${styles.swDot} ${cls}`}></span> {label}</button>
        {/each}
      </div>

      <div class={styles.colorRow}>
        <input
          type="color"
          class={styles.colorPicker}
          bind:value={ringColorHex}
          aria-label="Свой цвет кольца"
          onpointerdown={() => setBusyInput(true)}
          onchange={() => setBusyInput(false)}
          onblur={() => setBusyInput(false)}
        />
        <button type="button" class="btn sm" disabled={busy} onclick={applyCustomHex}>Применить цвет</button>
        <button type="button" class="btn sm" disabled={busy} onclick={() => void runAction({ action: "led", op: "off" })}>Погасить кольцо</button>
      </div>

      {#if Array.isArray(ring.patterns) && ring.patterns.length}
        <div class={styles.chips}>
          {#each ring.patterns as pat}
            <button
              type="button"
              class={styles.chipBtn}
              disabled={busy}
              onclick={() => void runAction({ action: "led", op: "pattern", pattern: pat })}
            >{PATTERNS[pat] || pat}</button>
          {/each}
        </div>
      {/if}
    </div>

    <div class={styles.subCard}>
      <div class={styles.subHead}>
        <h3>Передняя LED-матрица 25×16</h3>
        <div class="row">
          <span class={`${styles.pill} ${mx.running ? (mx.audio_source && mx.audio_source !== "none" ? styles.acc : styles.ok) : ""}`}>
            {mx.running ? (mx.audio_source && mx.audio_source !== "none" ? srcName : `Активна (${mx.mode || "auto"})`) : "Остановлена"}
          </span>
          <button
            type="button"
            class="btn sm"
            disabled={busy}
            onclick={() => void runAction({ action: "matrix", op: mx.running ? "stop" : "start" })}
          >{mx.running ? "Стоп" : "Старт"}</button>
        </div>
      </div>

      <div class="seg">
        {#each [["auto", "Авто-спектр"], ["face", "Лицо"], ["gif", "GIF"], ["info", "Инфо + часы"], ["viz", "Всегда спектр"], ["text", "Строка"], ["icon", "Иконка"], ["stock", "Сток"]] as [mId, mLbl]}
          <button
            type="button"
            class:on={(mx.mode || "auto") === mId}
            disabled={busy}
            onclick={() => void runAction({ action: "matrix", op: "set", mode: mId })}
          >{mLbl}</button>
        {/each}
      </div>

      <div class={styles.faceBlock}>
        <div class="row">
          <label class="sw">
            <input
              type="checkbox"
              checked={jarvisFaceOn}
              disabled={busy}
              onchange={(e) => void runAction({ action: "matrix", op: "set", jarvis_face: e.currentTarget.checked })}
            />
            <span class="tr"></span>
            <span>Лицо на матрице во время диалога с Джарвисом</span>
          </label>
        </div>

        <div class={styles.faceGrid}>
          {#each FACES as [fKey, fName] (fKey)}
            <button
              type="button"
              class={styles.faceBtn}
              aria-pressed={faceSkin === fKey}
              disabled={busy}
              onclick={() => void runAction({ action: "matrix", op: "set", face_skin: fKey })}
            >
              <img src={faceThumbs[`./max-faces/${fKey}.png`]} width="150" height="96" alt={fName} />
              <span>{fName}</span>
            </button>
          {/each}
        </div>

        <div class={styles.chips}>
          <span class="meta">Тест эмоции:</span>
          {#each FACE_MOODS as [mId, mLbl] (mId)}
            <button
              type="button"
              class={styles.chipBtn}
              disabled={busy}
              onclick={() => void runAction({ action: "matrix", op: "face_preview", face_mood: mId, duration: 4 })}
            >{mLbl}</button>
          {/each}
        </div>

        <div class={styles.chips}>
          <span class="meta">Галерея GIF:</span>
          {#each GIF_PRESETS as [gId, gLbl] (gId)}
            <button
              type="button"
              class={styles.chipBtn}
              disabled={busy}
              onclick={() => void runAction({ action: "matrix", op: "gif_preset", text: gId })}
            >{gLbl}</button>
          {/each}
        </div>

        <label class={styles.gifRow}>
          <span class="meta">Загрузить GIF 25×16 (до 64 КБ)</span>
          <input type="file" accept="image/gif,.gif" disabled={busy} onchange={handleGifUpload} />
        </label>
        {#if gifError}
          <p class={styles.gifErr} role="alert">{gifError}</p>
        {/if}
      </div>

      <div class={styles.chips}>
        {#each [["bars", "Столбики"], ["mirror", "Зеркало"], ["wave", "Волна"]] as [sId, sLbl]}
          <button
            type="button"
            class={styles.chipBtn}
            aria-pressed={(mx.viz_style || "bars") === sId}
            disabled={busy}
            onclick={() => void runAction({ action: "matrix", op: "set", viz_style: sId })}
          >{sLbl}</button>
        {/each}
        <button
          type="button"
          class={styles.chipBtn}
          aria-pressed={tickOn}
          disabled={busy}
          onclick={() => void runAction({ action: "matrix", op: "set", track_ticker: !tickOn })}
        >Трек на матрице: {tickOn ? "ВКЛ" : "ВЫКЛ"}</button>
      </div>

      <div class={styles.chips}>
        {#each [["music", "Нота"], ["heart", "Сердце"], ["smile", "Смайл"], ["bolt", "Молния"], ["sun", "Солнце"], ["moon", "Луна"]] as [icId, icLbl]}
          <button
            type="button"
            class={styles.chipBtn}
            aria-pressed={mx.mode === "icon" && mx.icon === icId}
            disabled={busy}
            onclick={() => void runAction({ action: "matrix", op: "set", mode: "icon", icon: icId })}
          >{icLbl}</button>
        {/each}
      </div>

      <form class={styles.cmdRow} onsubmit={submitMatrixText}>
        <input
          type="text"
          maxlength="96"
          placeholder="Текст на матрицу (рус/лат), напр. ПРИВЕТ МАКС"
          aria-label="Текст для LED-матрицы"
          value={matrixText}
          disabled={busy}
          onfocus={() => setBusyInput(true)}
          oninput={(e) => { matrixTextDraft = e.currentTarget.value; }}
          onblur={() => setBusyInput(false)}
        />
        <button type="submit" class="btn sm" disabled={busy || !matrixText.trim()}>На матрицу</button>
      </form>

      <form class={styles.cmdRow} onsubmit={submitInfoText}>
        <input
          type="text"
          maxlength="120"
          placeholder="Текст для режима «Инфо + часы» (led-info.txt)…"
          aria-label="Текст информера"
          bind:value={infoTextDraft}
          disabled={busy}
          onfocus={() => setBusyInput(true)}
          onblur={() => setBusyInput(false)}
        />
        <button type="submit" class="btn sm" disabled={busy || !infoTextDraft.trim()}>Обновить инфо</button>
      </form>

      <div class="stack">
        <div class={styles.sliderHdr}>
          <span>Яркость матрицы и визуализатора</span>
          <strong>{Math.round((brightness / 255) * 100)}%</strong>
        </div>
        <input
          type="range"
          min="16"
          max="255"
          step="1"
          value={brightness}
          disabled={busy}
          aria-label="Яркость матрицы"
          onpointerdown={() => setBusyInput(true)}
          oninput={(e) => { brightnessDraft = e.currentTarget.valueAsNumber; }}
          onchange={(e) => {
            const v = e.currentTarget.valueAsNumber;
            brightnessDraft = null;
            setBusyInput(false);
            void runAction({ action: "matrix", op: "set", brightness: v });
          }}
          onpointercancel={() => { brightnessDraft = null; setBusyInput(false); }}
        />
      </div>

      <div class={styles.chips}>
        <button
          type="button"
          class={styles.chipBtn}
          aria-pressed={nightOn}
          disabled={busy}
          onclick={() => void runAction({ action: "matrix", op: "set", night_enabled: !nightOn })}
        >Ночной режим ({mx.night_start ?? 23}:00–{mx.night_end ?? 8}:00): {nightOn ? "ВКЛ" : "ВЫКЛ"}</button>
        <button
          type="button"
          class={styles.chipBtn}
          aria-pressed={nightRingOn}
          disabled={busy}
          onclick={() => void runAction({ action: "matrix", op: "set", night_ring_off: !nightRingOn })}
        >Гасить кольцо ночью: {nightRingOn ? "ДА" : "НЕТ"}</button>
      </div>

      {#if nightOn}
        <div class={styles.nightTimes}>
          <div class="f">
            <label for="st-night-start">Начало (час)</label>
            <input
              id="st-night-start"
              type="number"
              min="0"
              max="23"
              value={mx.night_start ?? 23}
              disabled={busy}
              onchange={(e) => void runAction({ action: "matrix", op: "set", night_start: e.currentTarget.valueAsNumber })}
            />
          </div>
          <div class="f">
            <label for="st-night-end">Конец (час)</label>
            <input
              id="st-night-end"
              type="number"
              min="0"
              max="23"
              value={mx.night_end ?? 8}
              disabled={busy}
              onchange={(e) => void runAction({ action: "matrix", op: "set", night_end: e.currentTarget.valueAsNumber })}
            />
          </div>
          <div class="f">
            <label for="st-night-br">Ночная яркость ({Math.round((nightBright / 255) * 100)}%)</label>
            <input
              id="st-night-br"
              type="range"
              min="16"
              max="255"
              value={nightBright}
              disabled={busy}
              onpointerdown={() => setBusyInput(true)}
              oninput={(e) => { nightBrightDraft = e.currentTarget.valueAsNumber; }}
              onchange={(e) => {
                const v = e.currentTarget.valueAsNumber;
                nightBrightDraft = null;
                setBusyInput(false);
                void runAction({ action: "matrix", op: "set", night_brightness: v });
              }}
              onpointercancel={() => { nightBrightDraft = null; setBusyInput(false); }}
            />
          </div>
        </div>
      {/if}

      <form class={styles.cmdRow} onsubmit={submitAlert}>
        <input
          type="text"
          maxlength="160"
          placeholder="Оповещение на Станцию (бегущая строка + звук)…"
          aria-label="Текст оповещения"
          bind:value={alertText}
          disabled={busy}
          onfocus={() => setBusyInput(true)}
          onblur={() => setBusyInput(false)}
        />
        <button type="submit" class="btn sm primary" disabled={busy || !alertText.trim()}>Оповестить</button>
      </form>
      <div class={styles.chips}>
        {#each [["chime", "Звонок"], ["tts", "Озвучка Алисы"], ["none", "Без звука"]] as [sId, sLbl]}
          <button
            type="button"
            class={styles.chipBtn}
            aria-pressed={alertSound === sId}
            disabled={busy}
            onclick={() => { alertSound = sId; }}
          >{sLbl}</button>
        {/each}
      </div>
    </div>
  </div>
</section>
