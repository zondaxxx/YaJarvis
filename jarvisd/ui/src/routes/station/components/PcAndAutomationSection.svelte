<script>
  import styles from "./Station.module.css";

  let { data, busy, runAction, setBusyInput } = $props();

  let gameQuery = $state("");
  let sleepTarget = $state("all");

  let mon = $derived(data?.monitor || { ticker: "", hosts: [], updated_at: "" });
  let sleep = $derived(data?.sleep_timer || { remaining_sec: 0, targets: [], label: "Не активен" });
  let sleepActive = $derived((sleep.remaining_sec || 0) > 0);
  let pcHost = $derived(
    Array.isArray(data?.pc_hosts)
      ? data.pc_hosts.find((h) => h.name === "pc") || data.pc_hosts[0] || null
      : null
  );

  function pcRun(command, extra = {}) {
    return runAction({ action: "pc", op: "run", target: "pc", command, ...extra });
  }

  function submitGame(event) {
    event.preventDefault();
    const q = gameQuery.trim();
    if (!q || busy) return;
    gameQuery = "";
    setBusyInput(false);
    void pcRun("steam_launch", { text: q });
  }

  function hostOk(entry) {
    return typeof entry === "string" && entry.toUpperCase().includes(": OK");
  }
</script>

<section class="card" style="display:grid;gap:14px;margin-bottom:14px;">
  <div class={styles.subHead}>
    <h3>ПК, сценарии и мониторинг</h3>
    {#if pcHost?.ip}
      <span class="meta">{pcHost.name} · {pcHost.ip}</span>
    {/if}
  </div>

  <div class={styles.subCard}>
    <div class={styles.subHead}>
      <h3>Windows ПК</h3>
      <span class="meta">WOL · SSH · pcctl</span>
    </div>

    <div class={styles.chips}>
      <button type="button" class={styles.chipBtn} disabled={busy} onclick={() => void runAction({ action: "pc", op: "wake", target: "pc" })}>Разбудить (WOL)</button>
      <button type="button" class={styles.chipBtn} disabled={busy} onclick={() => void pcRun("status")}>Статус (CPU/GPU)</button>
      <button type="button" class={styles.chipBtn} disabled={busy} onclick={() => void pcRun("monitors_off")}>Мониторы выкл</button>
      <button type="button" class={styles.chipBtn} disabled={busy} onclick={() => void pcRun("minimize")}>Свернуть всё</button>
      <button type="button" class={styles.chipBtn} disabled={busy} onclick={() => void pcRun("lock")}>Блок</button>
      <button type="button" class={styles.chipBtn} disabled={busy} onclick={() => void pcRun("sleep")}>Сон</button>
      <button type="button" class={styles.chipBtn} disabled={busy} onclick={() => void runAction({ action: "pc", op: "run", target: "pc", command: "shutdown" }, "Выключить Windows ПК?")}>Выключить</button>
    </div>

    <div class={styles.chips}>
      <button type="button" class={styles.chipBtn} disabled={busy} onclick={() => void pcRun("audio_headphones")}>Наушники</button>
      <button type="button" class={styles.chipBtn} disabled={busy} onclick={() => void pcRun("audio_speakers")}>Колонки</button>
      <button type="button" class={styles.chipBtn} disabled={busy} onclick={() => void pcRun("audio_toggle")}>Перекл. звук</button>
      <button type="button" class={styles.chipBtn} disabled={busy} onclick={() => void pcRun("vol_up")}>Громче</button>
      <button type="button" class={styles.chipBtn} disabled={busy} onclick={() => void pcRun("vol_down")}>Тише</button>
      <button type="button" class={styles.chipBtn} disabled={busy} onclick={() => void pcRun("vol_mute")}>Mute</button>
      <button type="button" class={styles.chipBtn} disabled={busy} onclick={() => void pcRun("media_play_pause")}>⏯</button>
      <button type="button" class={styles.chipBtn} disabled={busy} onclick={() => void pcRun("media_next")}>⏭</button>
    </div>

    <div class={styles.chips}>
      <button type="button" class={styles.chipBtn} disabled={busy} onclick={() => void pcRun("discord")}>Discord</button>
      <button type="button" class={styles.chipBtn} disabled={busy} onclick={() => void pcRun("steam")}>Steam</button>
      <button type="button" class={styles.chipBtn} disabled={busy} onclick={() => void pcRun("spotify")}>Spotify</button>
      <button type="button" class={styles.chipBtn} disabled={busy} onclick={() => void pcRun("browser")}>Браузер</button>
      <button type="button" class={styles.chipBtn} disabled={busy} onclick={() => void pcRun("steam_list")}>Список игр</button>
    </div>

    <form class={styles.cmdRow} onsubmit={submitGame}>
      <input
        type="text"
        maxlength="48"
        placeholder="Игра в Steam (Dota 2, CS2, Atomic Heart…)"
        aria-label="Название игры в Steam"
        bind:value={gameQuery}
        disabled={busy}
        onfocus={() => setBusyInput(true)}
        onblur={() => setBusyInput(false)}
      />
      <button type="submit" class="btn sm primary" disabled={busy || !gameQuery.trim()}>Запустить</button>
    </form>
  </div>

  <div class={styles.subCard}>
    <div class={styles.subHead}>
      <h3>Сценарии комнаты и Таймер сна</h3>
      <span class={`${styles.pill} ${sleepActive ? styles.acc : ""}`}>{sleep.label || "Не активен"}</span>
    </div>

    <div class={styles.chips}>
      <button type="button" class={styles.chipBtn} disabled={busy} onclick={() => void runAction({ action: "scene", op: "pc_mode" })}>Режим ПК</button>
      <button type="button" class={styles.chipBtn} disabled={busy} onclick={() => void runAction({ action: "scene", op: "gaming" })}>Игровой режим</button>
      <button type="button" class={styles.chipBtn} disabled={busy} onclick={() => void runAction({ action: "scene", op: "gaming_off" })}>Выкл. игровой</button>
      <button type="button" class={styles.chipBtn} disabled={busy} onclick={() => void runAction({ action: "scene", op: "cinema" })}>Кино</button>
      <button type="button" class={styles.chipBtn} disabled={busy} onclick={() => void runAction({ action: "scene", op: "morning" })}>Доброе утро</button>
      <button type="button" class={styles.chipBtn} disabled={busy} onclick={() => void runAction({ action: "scene", op: "sleep" }, "Запустить «Спокойной ночи» (выключит свет, ТВ, PS5 и ПК)?")}>Спокойной ночи</button>
    </div>

    <div class={styles.chips}>
      {#each [["music", "Музыка"], ["tv", "ТВ"], ["pc", "ПК"], ["all", "Всё"]] as [val, label]}
        <button
          type="button"
          class={styles.chipBtn}
          aria-pressed={sleepTarget === val}
          disabled={busy}
          onclick={() => (sleepTarget = val)}
        >{label}</button>
      {/each}
      {#each [15, 30, 60, 90] as mins}
        <button
          type="button"
          class={styles.chipBtn}
          disabled={busy}
          onclick={() => void runAction({ action: "sleep_timer", op: "set", minutes: mins, target: sleepTarget })}
        >{mins}м</button>
      {/each}
      {#if sleepActive}
        <button type="button" class="btn sm" disabled={busy} onclick={() => void runAction({ action: "sleep_timer", op: "cancel" })}>Отменить</button>
      {/if}
    </div>
  </div>

  <div class={styles.subCard}>
    <div class={styles.subHead}>
      <h3>Монитор сети и эффекты матрицы</h3>
      <button type="button" class="btn sm" disabled={busy} onclick={() => void runAction({ action: "monitor", op: "refresh" })}>Обновить</button>
    </div>

    <div class={styles.pills}>
      {#if Array.isArray(mon.hosts) && mon.hosts.length > 0}
        {#each mon.hosts as h}
          <span class={`${styles.pill} ${hostOk(h) ? styles.ok : styles.bad}`}>{h}</span>
        {/each}
      {:else}
        <span class={styles.pill}>Нет данных по узлам</span>
      {/if}
    </div>

    {#if mon.ticker}
      <p class="meta" style="margin:0;font-family:var(--mono);">{mon.ticker}{mon.updated_at ? ` · ${mon.updated_at}` : ""}</p>
    {/if}

    <div class={styles.chips}>
      {#each [["auto", "Авто"], ["info", "Инфо"], ["rain", "Дождь"], ["fire", "Огонь"], ["life", "Жизнь"], ["snake", "Змейка"]] as [mode, label]}
        <button
          type="button"
          class={styles.chipBtn}
          disabled={busy}
          onclick={() => void runAction({ action: "matrix", op: "set", mode })}
        >{label}</button>
      {/each}
    </div>
  </div>
</section>
