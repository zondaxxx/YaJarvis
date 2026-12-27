<script module>
  const STATES = {
    IDLE: "Готова",
    LISTENING: "Слушает",
    BUSY: "Думает",
    SPEAKING: "Говорит",
    UNKNOWN: "Неизвестно",
  };

  function uptime(sec) {
    if (typeof sec !== "number" || !Number.isFinite(sec) || sec < 0) return "—";
    const s = Math.floor(sec);
    const d = Math.floor(s / 86400);
    const h = Math.floor((s % 86400) / 3600);
    const m = Math.floor((s % 3600) / 60);
    return (d ? `${d}д ` : "") + (h || d ? `${h}ч ` : "") + `${m}м`;
  }

  function ringSegments(leds) {
    const cx = 90;
    const cy = 90;
    const r = 68;
    const arr = Array.isArray(leds) && leds.length === 24 ? leds : Array.from({ length: 24 }, () => [0, 0, 0]);
    let lit = 0;
    const items = [];
    for (let i = 0; i < 24; i++) {
      const rgb = arr[i] || [0, 0, 0];
      const rv = Math.max(0, Math.min(255, Number(rgb[0]) || 0));
      const gv = Math.max(0, Math.min(255, Number(rgb[1]) || 0));
      const bv = Math.max(0, Math.min(255, Number(rgb[2]) || 0));
      const active = rv + gv + bv > 6;
      if (active) lit++;
      const a0 = ((i * 15 - 90) - 5.5) * Math.PI / 180;
      const a1 = ((i * 15 - 90) + 5.5) * Math.PI / 180;
      const x0 = cx + r * Math.cos(a0);
      const y0 = cy + r * Math.sin(a0);
      const x1 = cx + r * Math.cos(a1);
      const y1 = cy + r * Math.sin(a1);
      items.push({
        d: `M ${x0.toFixed(2)} ${y0.toFixed(2)} A ${r} ${r} 0 0 1 ${x1.toFixed(2)} ${y1.toFixed(2)}`,
        stroke: active ? `rgb(${rv},${gv},${bv})` : "rgba(255,255,255,0.09)",
        width: active ? "11" : "9",
      });
    }
    return { items, lit };
  }
</script>

<script>
  import { onMount } from "svelte";
  import { api, toast } from "#helpers/core.js";
  import LightsSection from "./LightsSection.svelte";
  import MediaSection from "./MediaSection.svelte";
  import PcAndAutomationSection from "./PcAndAutomationSection.svelte";
  import TvAndSpottersSection from "./TvAndSpottersSection.svelte";
  import styles from "./Station.module.css";

  const controller = new AbortController();
  const { signal } = controller;

  let data = $state.raw(null);
  let loading = $state(false);
  let busy = $state(false);
  let editing = $state(false);
  let cmdText = $state("");

  let online = $derived(data?.online === true || (data?.available !== false && Boolean(data?.device)));
  let dev = $derived(data?.device || {});
  let al = $derived(data?.alice || {});
  let ring = $derived(data?.ring || {});
  let gw = $derived(data?.gateway || {});
  let svc = $derived(data?.services || {});
  let aliceRunning = $derived(svc.maind?.running === true);
  let segs = $derived(ringSegments(ring.leds));
  let stateLabel = $derived(
    !online
      ? STATES.UNKNOWN
      : aliceRunning
        ? STATES[al.state] || al.state || "—"
        : "YaJarvis"
  );

  function setBusyInput(val) {
    editing = val;
  }

  async function loadStatus(force = false) {
    if (loading) return;
    if (!force && (editing || busy)) return;
    loading = true;
    try {
      const next = await api("GET", "/api/station/status", undefined, { signal });
      if (!signal.aborted && (!editing || force)) {
        data = next;
      }
    } catch (error) {
      if (!signal.aborted) {
        data = { online: false, available: data?.available ?? false, error: error.message };
      }
    } finally {
      loading = false;
    }
  }

  async function runAction(payload, confirmText = "") {
    if (busy) return;
    if (confirmText && !confirm(confirmText)) return;
    busy = true;
    try {
      const res = await api("POST", "/api/station/action", payload, { signal });
      toast(res?.message || "Выполнено");
      await loadStatus(true);
    } catch (error) {
      if (!signal.aborted) toast(error.message, true);
    } finally {
      busy = false;
    }
  }

  function submitCmd(event) {
    event.preventDefault();
    const txt = cmdText.trim();
    if (!txt || busy) return;
    cmdText = "";
    editing = false;
    void runAction({ action: "send_text", text: txt });
  }

  onMount(() => {
    void loadStatus(true);
    const id = setInterval(() => {
      if (!document.hidden && !editing && !busy) {
        void loadStatus(false);
      }
    }, 10000);
    return () => {
      clearInterval(id);
      controller.abort();
    };
  });
</script>

<div class="ph ph-row">
  <div>
    <h1>Станция Макс</h1>
    <p class="sub">
      <span class={`dot ${online ? "on" : data ? "off" : ""}`}></span>
      {dev.model || "Яндекс Станция Макс"} · {dev.ip || "192.168.1.47"}{online ? ` · аптайм ${uptime(dev.uptime_sec)}` : ""}
    </p>
  </div>
  <div class="actions">
    <button type="button" class="btn sm" disabled={loading || busy} onclick={() => void loadStatus(true)}>
      {loading ? "Обновляем…" : "Обновить"}
    </button>
  </div>
</div>

{#if !data}
  <div class="card">
    <h2>Подключаемся к Станции Макс…</h2>
    <p class="note">Читаем датчики, аудио, LED-кольцо, матрицу и состояние сервисов.</p>
  </div>
{:else if !online}
  <div class="card">
    <h2>Нет связи с агентом Станции</h2>
    <p class="note">{data.error || "Локальный агент alice-agent недоступен."}</p>
    {#if gw.ip}
      <p class="note">Шлюз eQuasar: {gw.ip} · {gw.status || "unknown"}</p>
    {/if}
  </div>
{:else}
  <section class={`card ${styles.hero}`}>
    <div class={styles.ringWrap}>
      <svg class={styles.ringSvg} viewBox="0 0 180 180" role="img" aria-label="LED-кольцо Станции Макс">
        <circle cx="90" cy="90" r="68" fill="none" stroke="rgba(255,255,255,0.06)" stroke-width="12" />
        {#each segs.items as seg}
          <path d={seg.d} fill="none" stroke-linecap="round" stroke-width={seg.width} stroke={seg.stroke} />
        {/each}
      </svg>
      <div class={styles.ringCore}>
        <span class={styles.ringState}>{stateLabel}</span>
        <span class={styles.ringSub}>{segs.lit ? `${segs.lit}/24 LED` : "Кольцо выкл"}</span>
      </div>
    </div>

    <div class={styles.heroInfo}>
      <div class={styles.heroTop}>
        <div>
          <h2>{dev.model || "Яндекс Станция Макс"}</h2>
          <p class="meta">{dev.hostname || "yandex-station-max"} · {dev.ip || "192.168.1.47"} · аптайм {uptime(dev.uptime_sec)}</p>
        </div>
        <div class={styles.pills}>
          <span class={`${styles.pill} ${styles.ok}`}>В сети</span>
          {#if aliceRunning}
            <span class={`${styles.pill} ${al.uniproxy_connected ? styles.ok : styles.warn}`}>
              {al.uniproxy_connected ? "Uniproxy WS" : "Uniproxy нет"}
            </span>
            <span class={`${styles.pill} ${al.push_connected ? styles.ok : ""}`}>
              {al.push_connected ? "Xiva Push" : "Xiva ждёт"}
            </span>
          {:else}
            <span class={`${styles.pill} ${styles.ok}`}>Режим без Алисы (YaJarvis)</span>
          {/if}
          <span class={`${styles.pill} ${dev.selinux === "Permissive" ? styles.ok : styles.warn}`}>
            SELinux: {dev.selinux || "—"}
          </span>
          <span class={`${styles.pill} ${gw.running ? styles.ok : styles.bad}`}>
            {gw.running ? "eQuasar Umbrel" : "eQuasar выкл"}
          </span>
          {#if gw.ota_blocked}
            <span class={`${styles.pill} ${styles.acc}`}>OTA блок</span>
          {/if}
        </div>
      </div>

      <div class={styles.replyBox}>
        {#if !aliceRunning}
          <small>Автономный режим</small>
          <p>Алиса отключена — микрофоны и голос работают через YaJarvis.</p>
        {:else if al.last_reply}
          <small>Последний ответ Алисы{al.last_reply_time ? ` · ${al.last_reply_time.slice(11, 19)}` : ""}</small>
          <p>«{al.last_reply}»</p>
        {:else}
          <small>Голосовой канал Алисы</small>
          <p>Алиса готова к запросам.</p>
        {/if}
      </div>

      {#if aliceRunning}
        <form class={styles.cmdRow} onsubmit={submitCmd}>
          <input
            type="text"
            maxlength="240"
            placeholder="Отправить команду напрямую в aliced (VinsCall)…"
            aria-label="Команда Алисе"
            bind:value={cmdText}
            disabled={busy}
            onfocus={() => setBusyInput(true)}
            onblur={() => setBusyInput(false)}
          />
          <button type="submit" class="btn sm primary" disabled={busy || !cmdText.trim()}>Отправить</button>
        </form>

        <div class={styles.chips}>
          {#each ["Включи свет", "Выключи свет", "Стоп", "Пауза", "Тише", "Громче", "Который час", "Какая погода"] as preset}
            <button
              type="button"
              class={styles.chipBtn}
              disabled={busy}
              onclick={() => void runAction({ action: "send_text", text: preset })}
            >{preset}</button>
          {/each}
        </div>
      {/if}
    </div>
  </section>

  <MediaSection {data} {busy} {runAction} {setBusyInput} />
  <PcAndAutomationSection {data} {busy} {runAction} {setBusyInput} />
  <LightsSection {data} {busy} {runAction} {setBusyInput} />
  <TvAndSpottersSection {data} {busy} {runAction} {setBusyInput} />
{/if}
