/**
 * DOPE Popup Controller (Grouped Collapsible Media Cards + Clear / Hide Controls)
 */

document.addEventListener("DOMContentLoaded", () => {
  const statusBadge = document.getElementById("statusBadge");
  const statusText = document.getElementById("statusText");
  const toggleFloatingBtn = document.getElementById("toggleFloatingBtn");
  const toggleAutoIntercept = document.getElementById("toggleAutoIntercept");
  const toggleExcludeSite = document.getElementById("toggleExcludeSite");
  const currentDomainEl = document.getElementById("currentDomain");
  const mediaCountEl = document.getElementById("mediaCount");
  const mediaListEl = document.getElementById("mediaList");
  const clearMediaBtn = document.getElementById("clearMediaBtn");
  const toggleMediaBtn = document.getElementById("toggleMediaBtn");
  const reconnectBtn = document.getElementById("reconnectBtn");
  const openAppBtn = document.getElementById("openAppBtn");
  const versionLabel = document.getElementById("versionLabel");

  let currentTab = null;
  let currentHost = "";
  let mediaHidden = false;

  chrome.tabs.query({ active: true, currentWindow: true }, (tabs) => {
    if (tabs && tabs[0]) {
      currentTab = tabs[0];
      try {
        const u = new URL(currentTab.url);
        currentHost = u.hostname;
        currentDomainEl.textContent = currentHost || "Browser Page";
      } catch (e) {
        currentDomainEl.textContent = "Browser Page";
      }
      loadSettings();
      fetchTabMedia();
    }
  });

  function updateStatus() {
    chrome.runtime.sendMessage({ action: "get_status" }, (res) => {
      if (chrome.runtime.lastError || !res) {
        statusBadge.className = "dope-status-badge disconnected";
        statusText.textContent = "Worker Inactive";
        return;
      }
      if (res.connected && res.appConnected) {
        statusBadge.className = "dope-status-badge connected";
        statusText.textContent = "Connected";
      } else if (res.connected) {
        statusBadge.className = "dope-status-badge standby";
        statusText.textContent = "Host Ready";
      } else {
        statusBadge.className = "dope-status-badge disconnected";
        statusText.textContent = "Disconnected";
      }
    });
  }

  updateStatus();
  setInterval(updateStatus, 3000);

  function loadSettings() {
    chrome.storage.local.get(["enableFloatingButton", "autoIntercept", "excludedDomains", "hidePopupMedia"], (data) => {
      toggleFloatingBtn.checked = data.enableFloatingButton !== false;
      toggleAutoIntercept.checked = data.autoIntercept !== false;
      const excluded = data.excludedDomains || [];
      toggleExcludeSite.checked = Boolean(currentHost && excluded.includes(currentHost));
      mediaHidden = Boolean(data.hidePopupMedia);
      applyMediaVisibility();
    });
  }

  function applyMediaVisibility() {
    if (!mediaListEl || !toggleMediaBtn) return;
    mediaListEl.style.display = mediaHidden ? "none" : "flex";
    toggleMediaBtn.textContent = mediaHidden ? "Show" : "Hide";
  }

  toggleFloatingBtn.addEventListener("change", () => {
    chrome.storage.local.set({ enableFloatingButton: toggleFloatingBtn.checked });
  });

  toggleAutoIntercept.addEventListener("change", () => {
    chrome.storage.local.set({ autoIntercept: toggleAutoIntercept.checked });
  });

  toggleExcludeSite.addEventListener("change", () => {
    chrome.storage.local.get(["excludedDomains"], (data) => {
      let excluded = data.excludedDomains || [];
      if (toggleExcludeSite.checked) {
        if (currentHost && !excluded.includes(currentHost)) excluded.push(currentHost);
      } else {
        excluded = excluded.filter((h) => h !== currentHost);
      }
      chrome.storage.local.set({ excludedDomains: excluded });
    });
  });

  if (toggleMediaBtn) {
    toggleMediaBtn.addEventListener("click", () => {
      mediaHidden = !mediaHidden;
      chrome.storage.local.set({ hidePopupMedia: mediaHidden });
      applyMediaVisibility();
    });
  }

  if (clearMediaBtn) {
    clearMediaBtn.addEventListener("click", () => {
      if (!currentTab) return;
      chrome.runtime.sendMessage({ action: "clear_tab_media", tabId: currentTab.id }, () => {
        mediaCountEl.textContent = "0";
        mediaListEl.innerHTML = `<div class="empty-state">No active streams detected</div>`;
      });
    });
  }

  if (openAppBtn) {
    openAppBtn.addEventListener("click", () => {
      chrome.runtime.sendMessage({ action: "show_main_app" });
    });
  }

  reconnectBtn.addEventListener("click", () => {
    statusText.textContent = "Connecting...";
    chrome.runtime.sendMessage({ action: "connect_native" }, () => {
      setTimeout(updateStatus, 250);
    });
  });

  function formatBytes(bytes, isEstimated = false) {
    if (!bytes || bytes <= 0) return "--";
    const k = 1024;
    const sizes = ["B", "KB", "MB", "GB"];
    const i = Math.floor(Math.log(bytes) / Math.log(k));
    const val = parseFloat((bytes / Math.pow(k, i)).toFixed(1)) + " " + sizes[i];
    return isEstimated ? `~${val}` : val;
  }

  function formatDuration(sec) {
    if (!sec || sec <= 0) return "";
    const m = Math.floor(sec / 60);
    const s = Math.floor(sec % 60);
    return `${m}:${String(s).padStart(2, "0")}`;
  }

  function isGenericName(name) {
    if (!name) return true;
    const rawStem = name.trim().replace(/\.[a-z0-9]{1,5}$/i, "");
    const low = rawStem.toLowerCase();
    if (/^AQ[A-Za-z0-9_-]{14,}/.test(rawStem)) return true;
    return (
      low === "video" ||
      low === "facebook" ||
      low === "home _ x" ||
      low === "home / x" ||
      low === "x" ||
      /^[a-z0-9]{1,2}$/i.test(low) ||
      /^(dailymotion|youtube|vubix|cinetaro|moviebox|officialmoviebox|moviesmela|hindilinks4u)$/i.test(low)
    );
  }

  function fetchTabMedia() {
    if (!currentTab) return;
    chrome.runtime.sendMessage({ action: "get_tab_media", tabId: currentTab.id }, (res) => {
      if (chrome.runtime.lastError || !res || !Array.isArray(res.media) || res.media.length === 0) {
        mediaCountEl.textContent = "0";
        mediaListEl.innerHTML = `<div class="empty-state">No active streams detected</div>`;
        return;
      }

      const tabTitle = res.tabTitle || currentTab.title || "Detected Video";
      // Group variants by video (masterUrl || url) so feeds stay organized into clean collapsible cards
      const groups = new Map();
      for (const m of res.media) {
        const key = m.masterUrl || m.url;
        if (!groups.has(key)) groups.set(key, []);
        groups.get(key).push(m);
      }

      const groupList = Array.from(groups.entries()).slice(-8).reverse();
      mediaCountEl.textContent = String(groupList.length);
      mediaListEl.innerHTML = "";

      groupList.forEach(([groupKey, variants], idx) => {
        const card = document.createElement("div");
        card.className = "media-group" + (idx > 0 ? " collapsed" : "");

        const first = variants[0];
        const durStr = formatDuration(first.durationSec);
        const rawTitle = !isGenericName(first.fileName)
          ? first.fileName.replace(/_[0-9]{3,4}p[^.]*\.[a-z0-9]+$/i, "")
          : (!isGenericName(tabTitle) ? tabTitle : `Video Stream #${idx + 1}`);

        const header = document.createElement("div");
        header.className = "media-group-header";
        header.innerHTML = `
          <span class="media-row-title" title="${rawTitle}">${rawTitle}</span>
          <span class="count-pill">${durStr ? durStr + " · " : ""}${variants.length}</span>
        `;
        header.addEventListener("click", () => card.classList.toggle("collapsed"));

        const body = document.createElement("div");
        body.className = "media-group-body";

        variants.slice(0, 6).forEach((m) => {
          const row = document.createElement("div");
          row.className = "media-row";

          const main = document.createElement("div");
          main.className = "media-row-main";

          const qText = m.quality && m.quality !== "Auto" ? m.quality : "Best Quality";
          const metaEl = document.createElement("span");
          metaEl.className = "media-row-title";
          metaEl.textContent = `${m.format || "MP4"} · ${qText}`;
          main.appendChild(metaEl);

          const sizeEl = document.createElement("span");
          sizeEl.className = "media-row-size";
          sizeEl.textContent = formatBytes(m.contentLength, m.isEstimated);

          row.appendChild(main);
          row.appendChild(sizeEl);

          row.addEventListener("click", () => {
            const isExtractor = currentHost.includes("youtube.com") || currentHost.includes("youtu.be") ||
                                currentHost.includes("dailymotion.com") || currentHost.includes("facebook.com");
            const dlUrl = isExtractor ? currentTab.url : (m.masterUrl || m.url);
            const isDirectFile = Boolean(!isExtractor && dlUrl && /\.(mp4|mkv|webm|m4v|mov|flv|avi|mp3|m4a)(\?|$)/i.test(dlUrl) && !dlUrl.includes(".m3u8") && !dlUrl.includes(".mpd"));
            chrome.runtime.sendMessage({
              action: "trigger_download",
              url: dlUrl,
              masterUrl: m.masterUrl || "",
              audioUrl: m.audioUrl || "",
              rawStreamUrl: m.url || "",
              pageUrl: currentTab.url,
              referer: m.referer || currentTab.url,
              title: rawTitle,
              fileName: !isGenericName(m.fileName) ? m.fileName : "",
              format: m.format || "MP4",
              quality: m.quality || "",
              itag: m.itag || 0,
              contentLength: m.contentLength || 0,
              isYouTube: currentHost.includes("youtube.com") || currentHost.includes("youtu.be"),
              isMediaStream: isDirectFile ? false : Boolean(isExtractor || m.isManifest || m.masterUrl || (m.format && (m.format.includes("HLS") || m.format.includes("DASH"))))
            });
            row.style.background = "rgba(34, 197, 94, 0.14)";
            row.style.borderColor = "rgba(34, 197, 94, 0.45)";
          });

          body.appendChild(row);
        });

        card.appendChild(header);
        card.appendChild(body);
        mediaListEl.appendChild(card);
      });
    });
  }
});
