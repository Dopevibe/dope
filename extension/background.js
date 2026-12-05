/**
 * DOPE Download Manager — Background Service Worker (Manifest V3)
 * Handles Native Messaging with dope-msg-host.exe and multi-site media detection.
 */

const NATIVE_HOST = "com.dope.download_manager";
const EXT_VERSION = "2.0.0";
let nativePort = null;
let isNativeConnected = false;
let lastAltKeyTimestamp = 0;
const recentDispatchedUrls = new Map();

function registerContextMenus() {
  if (!chrome.contextMenus) return;
  try {
    chrome.contextMenus.removeAll(() => {
      chrome.contextMenus.create({
        id: "dope-download-link",
        title: "Download with DOPE",
        contexts: ["link", "video", "audio", "image"]
      });
      chrome.contextMenus.create({
        id: "dope-download-media",
        title: "Download detected media with DOPE",
        contexts: ["page"]
      });
      chrome.contextMenus.create({
        id: "dope-download-all",
        title: "Download all links with DOPE",
        contexts: ["page", "selection"]
      });
    });
  } catch (e) {
    console.warn("[DOPE Background] contextMenus registration error:", e);
  }
}

if (chrome.contextMenus && chrome.contextMenus.onClicked) {
  chrome.contextMenus.onClicked.addListener((info, tab) => {
    const pageUrl = (tab && tab.url) || info.pageUrl || "";
    if (info.menuItemId === "dope-download-link") {
      const targetUrl = (info.linkUrl || info.srcUrl || "").trim();
      if (!targetUrl) return;
      const lowerUrl = targetUrl.toLowerCase();
      let isTorrentHttp = false;
      if (lowerUrl.startsWith("http://") || lowerUrl.startsWith("https://")) {
        try {
          const p = new URL(targetUrl).pathname.toLowerCase();
          if (p.endsWith(".torrent") || lowerUrl.includes(".torrent?")) isTorrentHttp = true;
        } catch (e) {}
      }
      if (lowerUrl.startsWith("magnet:") || isTorrentHttp) {
        // Use one-shot native messaging RPC so a freshly-woken MV3 service worker never drops the click
        sendNativeMessage({ action: "open_torrent", source: targetUrl }, (resp, err) => {
          if (err && chrome.notifications) {
            chrome.notifications.create({
              type: "basic",
              iconUrl: "icons/icon48.png",
              title: "DOPE Download Manager",
              message: "Could not reach DOPE desktop app. Make sure DOPE is installed and running."
            });
          }
        });
        return;
      }
      if (!lowerUrl.startsWith("http://") && !lowerUrl.startsWith("https://")) return;
      let fn = "";
      try {
        fn = decodeURIComponent(new URL(targetUrl).pathname.split("/").pop() || "");
      } catch (e) {}
      dispatchUrlWithCookies(targetUrl, fn || "download.bin", pageUrl, "Direct");
    } else if (info.menuItemId === "dope-download-media") {
      if (tab && tab.id && tabMediaStore.has(tab.id)) {
        const streams = Array.from(tabMediaStore.get(tab.id).values());
        if (streams.length > 0) {
          sendNativeMessage({
            action: "open_dialog",
            title: cleanMediaTitle(tab.title || "Detected Media"),
            tabUrl: pageUrl,
            streams: streams
          });
          return;
        }
      }
      if (chrome.notifications) {
        chrome.notifications.create({
          type: "basic",
          iconUrl: "icons/icon48.png",
          title: "DOPE Download Manager",
          message: "No active video/audio stream detected on this tab yet. Play the video briefly first."
        });
      }
    } else if (info.menuItemId === "dope-download-all" && tab && tab.id && chrome.scripting) {
      chrome.scripting.executeScript({
        target: { tabId: tab.id },
        func: () => {
          const out = [];
          const seen = new Set();
          document.querySelectorAll("a[href]").forEach((a) => {
            const href = a.href;
            if (href && (href.startsWith("http://") || href.startsWith("https://")) && !seen.has(href)) {
              if (/\.(pkg|zip|rar|7z|iso|tar\.gz|exe|msi|apk|apks|mp4|mkv|webm|mp3|flac|pdf)(\?|$)/i.test(href)) {
                seen.add(href);
                out.push(href);
              }
            }
          });
          return out.slice(0, 25);
        }
      }, (results) => {
        if (chrome.runtime.lastError || !results || !results[0]) return;
        const urls = results[0].result || [];
        urls.forEach((u) => {
          let fn = "";
          try { fn = decodeURIComponent(new URL(u).pathname.split("/").pop() || ""); } catch (e) {}
          dispatchUrlWithCookies(u, fn || "download.bin", pageUrl, "Direct");
        });
      });
    }
  });
}

function dispatchUrlWithCookies(targetUrl, fileName, refererUrl, formatStr, contentLength = 0) {
  const now = Date.now();
  for (const [k, ts] of recentDispatchedUrls.entries()) {
    if (now - ts > 10000) recentDispatchedUrls.delete(k);
  }
  if (recentDispatchedUrls.has(targetUrl)) return;
  recentDispatchedUrls.set(targetUrl, now);

  chrome.cookies.getAll({ url: targetUrl }, (cookieList) => {
    let cookieStr = "";
    if (!chrome.runtime.lastError && Array.isArray(cookieList) && cookieList.length > 0) {
      cookieStr = cookieList.map((c) => `${c.name}=${c.value}`).join("; ");
    }
    sendNativeMessage({
      action: "download",
      url: targetUrl,
      referer: refererUrl || "",
      cookies: cookieStr,
      userAgent: navigator.userAgent,
      fileName: fileName || "download.bin",
      contentLength: contentLength > 0 ? contentLength : 0,
      format: formatStr || "Direct"
    });
  });
}

// Per-tab detected media store: tabId -> Map<url, MediaRecord>
const tabMediaStore = new Map();
// Track child playlists spawned by parsed master playlists so players don't duplicate/overwrite variants
const parsedChildPlaylists = new Map();

// Default settings synced with storage
const DEFAULT_SETTINGS = {
  enableFloatingButton: true,
  autoIntercept: true,
  excludedDomains: [],
  autoSniffMedia: true,
  buttonPosition: "top-right"
};

let currentSettings = { ...DEFAULT_SETTINGS };

function loadCachedSettings() {
  chrome.storage.local.get(DEFAULT_SETTINGS, (stored) => {
    currentSettings = { ...DEFAULT_SETTINGS, ...stored };
  });
}

chrome.storage.onChanged.addListener((changes, areaName) => {
  if (areaName !== "local") return;
  for (const [key, change] of Object.entries(changes)) {
    currentSettings[key] = change.newValue;
  }
});

chrome.runtime.onInstalled.addListener(() => {
  chrome.storage.local.get(DEFAULT_SETTINGS, (stored) => {
    chrome.storage.local.set(stored);
    currentSettings = { ...DEFAULT_SETTINGS, ...stored };
  });
  registerContextMenus();
  connectNativeHost();
});

chrome.runtime.onStartup.addListener(() => {
  loadCachedSettings();
  registerContextMenus();
  connectNativeHost();
});

// Connect to C++ Native Messaging Host
function connectNativeHost() {
  if (nativePort) {
    try { nativePort.disconnect(); } catch (e) {}
    nativePort = null;
  }

  try {
    nativePort = chrome.runtime.connectNative(NATIVE_HOST);

    nativePort.onMessage.addListener((msg) => {
      handleNativeMessage(msg);
    });

    nativePort.onDisconnect.addListener(() => {
      const err = chrome.runtime.lastError ? chrome.runtime.lastError.message : "Disconnected";
      console.warn("[DOPE Background] Native host disconnected:", err);
      isNativeConnected = false;
      nativePort = null;
    });

    isNativeConnected = true;
    nativePort.postMessage({ action: "ping", version: EXT_VERSION, client: "DOPE-Extension-MV3" });
  } catch (err) {
    console.warn("[DOPE Background] Failed to connect native host:", err);
    isNativeConnected = false;
    nativePort = null;
  }
}

function sendNativeMessage(msg, onReply) {
  try {
    if (!nativePort) {
      connectNativeHost();
    }
    if (nativePort && !onReply) {
      nativePort.postMessage(msg);
      return true;
    }
  } catch (e) {
    nativePort = null;
    isNativeConnected = false;
  }

  // Fallback / explicit RPC via one-shot sendNativeMessage so clicks never drop
  try {
    chrome.runtime.sendNativeMessage(NATIVE_HOST, msg, (response) => {
      const err = chrome.runtime.lastError;
      if (err) {
        isNativeConnected = false;
        if (onReply) onReply(null, err.message);
      } else {
        isNativeConnected = true;
        if (onReply) onReply(response, null);
      }
    });
    return true;
  } catch (e) {
    if (onReply) onReply(null, e.message);
    return false;
  }
}

function handleNativeMessage(msg) {
  if (msg && (msg.action === "pong" || msg.status === "ok")) {
    isNativeConnected = true;
  }
}

function cleanMediaTitle(rawTitle) {
  if (!rawTitle) return "";
  return rawTitle
    .replace(/^\(\d+\)\s*/, "")
    .replace(/^(KickAssAnime|KAA|Dramacool|Vubix|Cinetaro|MovieBox|MoviesMela|HindiLinks4u)\s*[-–|•:]\s*/i, "")
    .replace(/\s*[-–|•]\s*(Watch Online Free in HD|Watch Online Free|Watch online|Watch on Vubix Anime|Watch|Full Movie|From Player 2 Below|From Player|KickAssAnime|Dramacool|KAA|Vubix|Cinetaro|MovieBox|MoviesMela|HindiLinks4u|YouTube|Dailymotion|Facebook|GNN|HD).*$/i, "")
    .replace(/\s*[-–|•]\s*(Cat player|3rd Player|Server \d+|VidStreaming|VidStreaming Player).*$/i, "")
    .replace(/[/\\?%*:|"<>~#]/g, "_")
    .replace(/\s+/g, " ")
    .trim();
}

function isGenericFileName(name) {
  if (!name) return true;
  const raw = name.trim();
  const low = raw.toLowerCase();
  const stem = low.replace(/\.[a-z0-9]{1,5}$/, "");
  const rawStem = raw.replace(/\.[a-z0-9]{1,5}$/i, "");
  // Reject opaque CDN base64/hash stems (e.g., Facebook fbcdn AQNufqyo4Xr0VMP_...mp4)
  const isOpaqueCdnHash =
    /^AQ[A-Za-z0-9_-]{14,}/.test(rawStem) ||
    (rawStem.length >= 22 &&
      !/\s/.test(rawStem) &&
      /^[A-Za-z0-9_-]+$/.test(rawStem) &&
      /[0-9]/.test(rawStem) &&
      /[A-Z]/.test(rawStem) &&
      /[a-z]/.test(rawStem));
  if (
    !stem ||
    isOpaqueCdnHash ||
    /^[a-z0-9]{1,2}$/i.test(stem) ||
    /^(facebook|home\s*[_\/-]\s*x|x|twitter|instagram|tiktok|dailymotion|dailymotion video player|youtube|vubix|cinetaro|moviebox|officialmoviebox|moviesmela|hindilinks4u|stream|videoplayback|manifest|playlist|master|index|chunklist|media|player|embed|watch|download|file|clip|movie|episode|hq|lq|hd|sd|fhd|uhd|raw|vid|mov|src|out|tmp|bin|auto|new message!?)$/i.test(stem)
  ) {
    return true;
  }
  return (
    low === "video.mp4" ||
    low === "download.bin" ||
    low.includes("cat player") ||
    low.includes("3rd player") ||
    low.includes("vidstreaming") ||
    low.startsWith("player") ||
    low.startsWith("server") ||
    low.startsWith("media_") ||
    low.includes("videoplayback") ||
    low.includes("proxy-stream") ||
    low.endsWith(".m3u8") ||
    low.endsWith(".mpd") ||
    low.endsWith(".bin") ||
    low.startsWith("playlist") ||
    low.startsWith("index") ||
    low.startsWith("master")
  );
}

// Media sniffing rules (MPEG-TS video/mp2t omitted so .ts segments do not flood stream lists)
const MEDIA_EXTENSIONS = /\.(mp4|webm|mkv|flv|m4v|m4a|mp3|ogg|aac|opus|m3u8|mpd)(\?.*)?$/i;

const MEDIA_CONTENT_TYPES = [
  "video/mp4",
  "video/webm",
  "video/ogg",
  "video/quicktime",
  "video/x-matroska",
  "video/x-flv",
  "application/x-mpegurl",
  "application/vnd.apple.mpegurl",
  "audio/mpegurl",
  "application/dash+xml",
  "audio/mp4",
  "audio/mpeg",
  "audio/webm",
  "audio/ogg",
  "audio/aac"
];

function parseContentRangeTotal(val) {
  if (!val) return 0;
  const match = val.match(/bytes\s+(?:\d+-\d+|\*)\/(\d+)/i);
  if (match && match[1]) {
    const parsed = parseInt(match[1], 10);
    return Number.isFinite(parsed) ? parsed : 0;
  }
  return 0;
}

function formatQualityFromResolution(resStr, fallbackBw, customName) {
  if (customName && !/^\d+$/.test(customName)) {
    return customName;
  }
  if (resStr) {
    const h = parseInt(resStr.split("x")[1] || "0", 10);
    if (h >= 2160) return "2160p 4K";
    if (h >= 1440) return "1440p 2K";
    if (h >= 1080) return "1080p FHD";
    if (h >= 720) return "720p HD";
    if (h >= 480) return "480p SD";
    if (h >= 360) return "360p";
    if (h >= 240) return "240p";
    if (h > 0) return `${h}p`;
  }
  if (fallbackBw && fallbackBw > 0) {
    return `${Math.round(fallbackBw / 1000)} kbps`;
  }
  return "Auto";
}

function updateRecordFileNamesForTab(tabId, cleanTitle) {
  if (!cleanTitle || cleanTitle.length < 2 || !tabMediaStore.has(tabId)) return;
  for (const rec of tabMediaStore.get(tabId).values()) {
    if (isGenericFileName(rec.fileName)) {
      const ext = rec.format && rec.format.toLowerCase().includes("webm") ? "webm" :
                  (rec.format && rec.format.toLowerCase().includes("m4a") ? "m4a" : "mp4");
      const qTag = rec.quality && rec.quality !== "Auto" ? `_${rec.quality.replace(/[^a-zA-Z0-9]/g, "")}` : "";
      rec.fileName = `${cleanTitle}${qTag}.${ext}`;
    }
  }
}

// Sniff network responses for downloadable media streams
chrome.webRequest.onHeadersReceived.addListener(
  (details) => {
    if (details.tabId < 0 || details.method !== "GET") return;
    if (currentSettings.autoSniffMedia === false) return;

    let contentType = "";
    let contentLength = 0;
    let contentRangeTotal = 0;
    let contentDisposition = "";

    if (details.responseHeaders) {
      for (const h of details.responseHeaders) {
        const name = h.name.toLowerCase();
        if (name === "content-type") {
          contentType = (h.value || "").toLowerCase();
        } else if (name === "content-length") {
          const parsed = parseInt(h.value || "0", 10);
          if (Number.isFinite(parsed)) contentLength = parsed;
        } else if (name === "content-range") {
          contentRangeTotal = parseContentRangeTotal(h.value || "");
        } else if (name === "content-disposition") {
          contentDisposition = h.value || "";
        }
      }
    }

    // Ignore subtitle tracks and segment chunks early
    let decodedUrl = details.url;
    try { decodedUrl = decodeURIComponent(details.url); } catch (e) {}
    const decodedLower = decodedUrl.toLowerCase();
    if (contentType.includes("text/vtt") || decodedLower.includes(".vtt") ||
        decodedLower.includes(".ts?") || decodedLower.endsWith(".ts") ||
        decodedLower.endsWith(".m4s") || decodedLower.includes(".m4s?")) {
      return;
    }

    const isMediaMime = MEDIA_CONTENT_TYPES.some((mime) => contentType.includes(mime));
    const isMediaUrl = MEDIA_EXTENSIONS.test(decodedUrl);
    const isYouTubeStream = details.url.includes("googlevideo.com/videoplayback");
    const isLinkedInMedia = decodedLower.includes("dms.licdn.com/playlist/vid/");
    const isMetaCdnMedia = decodedLower.includes("cdninstagram.com/") || decodedLower.includes("fbcdn.net/");

    if (!isMediaMime && !isMediaUrl && !isYouTubeStream && !isLinkedInMedia) {
      return;
    }

    const isManifest = contentType.includes("mpegurl") ||
                       contentType.includes("dash+xml") ||
                       decodedLower.includes(".m3u8") ||
                       decodedLower.includes(".mpd") ||
                       (isLinkedInMedia && decodedLower.includes("/dash/"));

    // If this manifest URL is already tracked as a child variant of a parsed master playlist, skip duplicating
    if (isManifest && parsedChildPlaylists.has(details.tabId) && parsedChildPlaylists.get(details.tabId).has(details.url)) {
      return;
    }

    let streamUrl = details.url;
    let format = "MP4";
    let quality = "Auto";
    let isAudio = false;
    let itag = 0;
    let resolvedSize = contentRangeTotal > 0 ? contentRangeTotal : contentLength;
    let isMetaRangeChunk = false;

    if (isMetaCdnMedia && !isManifest) {
      try {
        const u = new URL(details.url);
        const hadByteRange = u.searchParams.has("bytestart") || u.searchParams.has("byteend");
        if (hadByteRange) {
          isMetaRangeChunk = true;
          u.searchParams.delete("bytestart");
          u.searchParams.delete("byteend");
          streamUrl = u.toString();
          // Single 3-second playback chunk Content-Length is NOT the real full video size!
          if (contentRangeTotal === 0) resolvedSize = 0;
        }
        const efgParam = u.searchParams.get("efg");
        if (efgParam) {
          try {
            const decodedEfg = atob(efgParam.replace(/-/g, "+").replace(/_/g, "/")).toLowerCase();
            if (decodedEfg.includes("audio") && !decodedEfg.includes("video")) {
              isAudio = true;
              format = "M4A (Audio)";
            } else {
              const qm = decodedEfg.match(/(1080|720|540|480|360)p/);
              if (qm) quality = `${qm[1]}p`;
            }
          } catch (e) {}
        }
      } catch (e) {}
    }

    if (isLinkedInMedia && !isManifest) {
      // Progressive LinkedIn MP4s expose resolution directly in path (e.g., mp4-720p-30fp-crf28)
      const liRes = decodedLower.match(/mp4-(\d{3,4})p/);
      if (liRes) {
        const h = parseInt(liRes[1], 10);
        quality = h >= 1080 ? "1080p FHD" : (h >= 720 ? "720p HD" : `${h}p`);
      }
      format = "MP4";
    }

    if (isYouTubeStream) {
      try {
        const u = new URL(details.url);
        itag = parseInt(u.searchParams.get("itag") || "0", 10);
        const clenParam = parseInt(u.searchParams.get("clen") || "0", 10);
        if (clenParam > 0) resolvedSize = clenParam;
        u.searchParams.delete("range");
        u.searchParams.delete("rn");
        u.searchParams.delete("rbuf");
        u.searchParams.delete("sq");
        u.searchParams.delete("ump");
        streamUrl = u.toString();

        const itagMap = {
          18: { q: "360p (Audio+Video)", f: "MP4", a: false },
          22: { q: "720p HD (Audio+Video)", f: "MP4", a: false },
          299: { q: "1080p50 FHD", f: "MP4", a: false },
          303: { q: "1080p50 FHD", f: "WebM", a: false },
          399: { q: "1080p50 FHD", f: "MP4 (AV1)", a: false },
          137: { q: "1080p FHD", f: "MP4", a: false },
          248: { q: "1080p FHD", f: "WebM", a: false },
          298: { q: "720p50 HD", f: "MP4", a: false },
          302: { q: "720p50 HD", f: "WebM", a: false },
          398: { q: "720p50 HD", f: "MP4 (AV1)", a: false },
          136: { q: "720p HD", f: "MP4", a: false },
          247: { q: "720p HD", f: "WebM", a: false },
          135: { q: "480p", f: "MP4", a: false },
          244: { q: "480p", f: "WebM", a: false },
          397: { q: "480p", f: "MP4 (AV1)", a: false },
          134: { q: "360p", f: "MP4", a: false },
          243: { q: "360p", f: "WebM", a: false },
          396: { q: "360p", f: "MP4 (AV1)", a: false },
          133: { q: "240p", f: "MP4", a: false },
          160: { q: "144p", f: "MP4", a: false },
          140: { q: "Audio (128 kbps)", f: "M4A", a: true },
          251: { q: "Audio (160 kbps)", f: "WebM", a: true },
          250: { q: "Audio (70 kbps)", f: "WebM", a: true },
          249: { q: "Audio (50 kbps)", f: "WebM", a: true }
        };

        const itagInfo = itagMap[itag] || { q: `Stream (${itag})`, f: "Video", a: false };
        quality = itagInfo.q;
        format = itagInfo.f;
        isAudio = itagInfo.a;
      } catch (e) {}
    } else if (isManifest) {
      // Never use small playlist text Content-Length as the video's file size
      resolvedSize = 0;
      if (contentType.includes("dash") || decodedLower.includes(".mpd")) {
        format = "DASH Stream";
      } else {
        format = "HLS Stream";
      }
    } else {
      // Skip known HLS/DASH media chunks and fMP4 segment bursts on active manifest tabs
      if (typeof knownHlsSegments !== "undefined" && knownHlsSegments.get(details.tabId)?.has(streamUrl)) {
        return;
      }
      const hasTabManifest = Array.from(tabMediaStore.get(details.tabId)?.values() || []).some((r) => r.isManifest);
      if (hasTabManifest && /\/s\/v1\.|segment|chunk|frag|init-/i.test(streamUrl) && resolvedSize > 0 && resolvedSize < 4 * 1024 * 1024) {
        return;
      }
      // On Instagram/Facebook, skip standalone tiny audio-only DASH chunks from cluttering the video list (pair them instead)
      if (isMetaCdnMedia && isAudio) {
        const tabMapRef = tabMediaStore.get(details.tabId);
        if (tabMapRef) {
          for (const rec of tabMapRef.values()) {
            if (!rec.isAudio && !rec.audioUrl && (rec.url.includes("cdninstagram.com") || rec.url.includes("fbcdn.net"))) {
              rec.audioUrl = streamUrl;
            }
          }
        }
        return;
      }
      // Progressive stream: allow Meta stripped full-URL records with resolvedSize == 0 (we probe true full size below!)
      if (!isMetaRangeChunk && resolvedSize > 0 && resolvedSize < 524288) {
        return;
      }
      if (decodedLower.includes("init") || decodedLower.includes("segment-") || decodedLower.includes("/seg-")) {
        if (resolvedSize < 1024 * 1024) return;
      }

      if (contentType.includes("webm") || decodedLower.includes(".webm")) format = "WebM";
      else if (contentType.includes("x-matroska") || decodedLower.includes(".mkv")) format = "MKV";
      else if (contentType.includes("audio") || decodedLower.match(/\.(mp3|m4a|aac|opus)(\?|$)/i)) {
        format = "Audio";
        isAudio = true;
      }
    }

    let fileName = "";
    if (contentDisposition) {
      const match = contentDisposition.match(/filename[^;=\n]*=((['"]).*?\2|[^;\n]*)/i);
      if (match && match[1]) {
        fileName = match[1].replace(/['"]/g, "").trim();
      }
    }
    if (!fileName && !isManifest) {
      try {
        const u = new URL(decodedUrl.includes("url=http") ? streamUrl : decodedUrl);
        const p = u.pathname.split("/").pop();
        if (p && p.length > 2 && !isGenericFileName(p) && !p.includes(".")) {
          // ignore extensionless endpoints
        } else if (p && p.length > 4 && !isGenericFileName(p)) {
          fileName = p;
        }
      } catch (e) {}
    }
    if (!isManifest && (!quality || quality === "Auto")) {
      const qMatch = `${fileName} ${decodedUrl}`.match(/(?:^|[^0-9])(2160|1440|1080|720|480|360|240)p(?:[^a-zA-Z0-9]|$)/i);
      if (qMatch) {
        const h = parseInt(qMatch[1], 10);
        if (h >= 2160) quality = "2160p 4K";
        else if (h >= 1440) quality = "1440p QHD";
        else if (h >= 1080) quality = "1080p FHD";
        else if (h >= 720) quality = "720p HD";
        else if (h >= 480) quality = "480p SD";
        else quality = `${h}p`;
      }
    }
    if (!fileName) {
      const ext = format.toLowerCase().includes("m4a") || isAudio ? "m4a" :
                  (format.toLowerCase().includes("webm") ? "webm" : "mp4");
      fileName = `video.${ext}`;
    }

    const referer = details.initiator || details.documentUrl || "";
    const record = {
      url: streamUrl,
      masterUrl: "",
      audioUrl: "",
      referer: referer,
      itag: itag,
      format: format,
      quality: quality,
      contentType: contentType,
      contentLength: resolvedSize,
      fileName: fileName,
      isAudio: isAudio,
      isManifest: isManifest,
      timestamp: Date.now()
    };

    if (!tabMediaStore.has(details.tabId)) {
      tabMediaStore.set(details.tabId, new Map());
    }
    const tabMap = tabMediaStore.get(details.tabId);
    const existingRec = tabMap.get(streamUrl);
    if (existingRec && (existingRec.masterUrl || (existingRec.quality && existingRec.quality !== "Auto") || (isMetaRangeChunk && existingRec.contentLength > 0))) {
      return;
    }
    if (isManifest && parsedChildPlaylists.get(details.tabId)?.has(streamUrl)) {
      return;
    }
    tabMap.set(streamUrl, record);

    const isHlsManifest = contentType.includes("mpegurl") || decodedLower.includes(".m3u8") || /\.m3u(\?|$)/i.test(decodedLower);
    (async () => {
      // On Instagram/Facebook stripped byte-range URLs, probe the full file ONCE to get true total size (never chunk size!)
      if (isMetaRangeChunk && record.contentLength === 0) {
        try {
          let trueLen = 0;
          try {
            const hr = await fetch(streamUrl, { method: "HEAD", credentials: "omit" });
            if (hr && hr.ok) {
              const cl = parseInt(hr.headers.get("content-length") || "0", 10);
              if (Number.isFinite(cl) && cl > 0) trueLen = cl;
            }
          } catch (e) {}
          if (trueLen === 0) {
            try {
              const rr = await fetch(streamUrl, { headers: { Range: "bytes=0-0" }, credentials: "omit" });
              if (rr && (rr.status === 206 || rr.ok)) {
                trueLen = parseContentRangeTotal(rr.headers.get("content-range") || "") ||
                          parseInt(rr.headers.get("content-length") || "0", 10) || 0;
              }
            } catch (e) {}
          }
          if (trueLen > 0) {
            record.contentLength = trueLen;
          }
        } catch (e) {}
      }
      if (isHlsManifest) {
        await Promise.race([
          parseHlsManifestAsync(streamUrl, details.tabId, referer),
          new Promise((r) => setTimeout(r, 2200))
        ]);
      }
      await new Promise((resolve) => {
        chrome.tabs.get(details.tabId, (tab) => {
          if (!chrome.runtime.lastError && tab && tab.title) {
            const ct = typeof sanitizeTabTitle === "function" ? sanitizeTabTitle(tab.title) : cleanMediaTitle(tab.title);
            if (ct) updateRecordFileNamesForTab(details.tabId, ct);
          }
          resolve();
        });
      });
      const currentEntry = tabMediaStore.get(details.tabId)?.get(streamUrl);
      if (!isHlsManifest || currentEntry) {
        chrome.tabs.sendMessage(details.tabId, {
          action: "media_detected",
          media: currentEntry || record
        }).catch(() => {});
      }
    })();
  },
  { urls: ["<all_urls>"] },
  ["responseHeaders"]
);

function parseAttributeList(attrLine) {
  const attrs = {};
  const re = /([A-Z0-9-]+)=("([^"]*)"|([^,]*))/g;
  let m;
  while ((m = re.exec(attrLine)) !== null) {
    attrs[m[1]] = m[3] !== undefined ? m[3] : m[4];
  }
  return attrs;
}

async function analyzeMediaPlaylist(playlistUrl, tabId) {
  try {
    let resp;
    try {
      resp = await fetch(playlistUrl, { credentials: "include" });
    } catch (e) {}
    if (!resp || !resp.ok) {
      try {
        resp = await fetch(playlistUrl, { credentials: "omit" });
      } catch (e) {}
    }
    if (!resp || !resp.ok) return null;
    const text = await resp.text();
    if (!text.includes("#EXTM3U")) return null;

    const lines = text.split(/\r?\n/);
    let totalDuration = 0;
    let byteRangeSum = 0;
    let isSubtitlePlaylist = false;
    const segUrls = [];

    if (tabId && typeof knownHlsSegments !== "undefined" && !knownHlsSegments.has(tabId)) {
      knownHlsSegments.set(tabId, new Set());
    }
    const segSet = tabId && typeof knownHlsSegments !== "undefined" ? knownHlsSegments.get(tabId) : null;

    for (let i = 0; i < lines.length; i++) {
      const line = lines[i].trim();
      if (!line) continue;
      if (line.startsWith("#EXT-X-MAP:")) {
        const attrs = parseAttributeList(line.substring(11));
        if (attrs.URI && segSet) {
          try {
            segSet.add(new URL(attrs.URI, playlistUrl).href);
          } catch (e) {}
        }
      } else if (line.startsWith("#EXTINF:")) {
        const dur = parseFloat(line.substring(8).split(",")[0]);
        if (Number.isFinite(dur) && dur > 0) totalDuration += dur;
      } else if (line.startsWith("#EXT-X-BYTERANGE:")) {
        const len = parseInt(line.substring(17).split("@")[0], 10);
        if (Number.isFinite(len) && len > 0) byteRangeSum += len;
      } else if (!line.startsWith("#")) {
        if (line.toLowerCase().includes(".vtt")) {
          isSubtitlePlaylist = true;
          break;
        }
        try {
          const absUrl = new URL(line, playlistUrl).href;
          segUrls.push(absUrl);
          if (segSet) segSet.add(absUrl);
        } catch (e) {}
      }
    }

    if (isSubtitlePlaylist) {
      return { isSubtitle: true, duration: 0, byteSize: 0 };
    }

    // Purge any already-recorded fMP4 segments for this tab if we just learned their URLs
    if (segSet && tabId && tabMediaStore.has(tabId)) {
      const tMap = tabMediaStore.get(tabId);
      for (const sUrl of segSet) {
        if (tMap.has(sUrl)) tMap.delete(sUrl);
      }
    }

    let measuredSize = byteRangeSum;
    if (measuredSize === 0 && segUrls.length > 0 && segUrls.length < 300) {
      measuredSize = 0;
    }

    return {
      isSubtitle: false,
      duration: totalDuration,
      byteSize: measuredSize,
      segCount: segUrls.length,
      firstSegUrl: segUrls[0] || "",
      midSegUrl: segUrls.length > 2 ? segUrls[Math.floor(segUrls.length / 2)] : (segUrls[0] || "")
    };
  } catch (e) {
    return null;
  }
}

async function parseHlsManifestAsync(manifestUrl, tabId, initiator) {
  try {
    if (parsedChildPlaylists.has(tabId) && parsedChildPlaylists.get(tabId).has(manifestUrl)) {
      return;
    }
    const preRec = tabMediaStore.get(tabId)?.get(manifestUrl);
    if (preRec && preRec.masterUrl && preRec.quality && preRec.quality !== "Auto") {
      return;
    }

    let resp;
    try {
      resp = await fetch(manifestUrl, { credentials: "include" });
    } catch (e) {}
    if (!resp || !resp.ok) {
      try {
        resp = await fetch(manifestUrl, { credentials: "omit" });
      } catch (e) {}
    }
    if (!resp || !resp.ok) return;

    const text = await resp.text();
    if (!text.includes("#EXTM3U")) return;

    if (text.includes("#EXT-X-STREAM-INF")) {
      const lines = text.split(/\r?\n/);
      const audioGroups = new Map();
      const variants = [];
      let currentInfo = null;

      for (let i = 0; i < lines.length; i++) {
        const line = lines[i].trim();
        if (!line) continue;

        if (line.startsWith("#EXT-X-MEDIA:")) {
          const attrs = parseAttributeList(line.substring(13));
          if (attrs["TYPE"] === "AUDIO" && attrs["GROUP-ID"] && attrs["URI"]) {
            try {
              const absAudioUrl = new URL(attrs["URI"], manifestUrl).href;
              if (!audioGroups.has(attrs["GROUP-ID"])) {
                audioGroups.set(attrs["GROUP-ID"], absAudioUrl);
              }
            } catch (e) {}
          }
        } else if (line.startsWith("#EXT-X-STREAM-INF:")) {
          const attrs = parseAttributeList(line.substring(18));
          const codecs = (attrs["CODECS"] || "").toLowerCase();
          // Skip audio-only variants if listed alongside video variants when resolution absent
          currentInfo = {
            avgBandwidth: parseInt(attrs["AVERAGE-BANDWIDTH"] || "0", 10) || 0,
            bandwidth: parseInt(attrs["BANDWIDTH"] || "0", 10) || 0,
            resolution: attrs["RESOLUTION"] || "",
            name: attrs["NAME"] || "",
            audioGroup: attrs["AUDIO"] || "",
            codecs: codecs
          };
        } else if (!line.startsWith("#") && currentInfo) {
          try {
            const absUrl = new URL(line, manifestUrl).href;
            if (!absUrl.toLowerCase().includes(".vtt")) {
              currentInfo.url = absUrl;
              variants.push(currentInfo);
            }
          } catch (e) {}
          currentInfo = null;
        }
      }

      if (variants.length === 0) return;

      // Mark all variant & audio playlists as children so they never overwrite this master parse
      if (!parsedChildPlaylists.has(tabId)) {
        parsedChildPlaylists.set(tabId, new Set());
      }
      const childSet = parsedChildPlaylists.get(tabId);
      for (const v of variants) childSet.add(v.url);
      for (const aUrl of audioGroups.values()) childSet.add(aUrl);

      variants.sort((a, b) => {
        const resA = a.resolution ? parseInt(a.resolution.split("x")[1] || "0", 10) : 0;
        const resB = b.resolution ? parseInt(b.resolution.split("x")[1] || "0", 10) : 0;
        if (resB !== resA) return resB - resA;
        return (b.avgBandwidth || b.bandwidth) - (a.avgBandwidth || a.bandwidth);
      });

      // Analyze first variant media playlist for exact total duration & segment URLs
      const probeStats = await analyzeMediaPlaylist(variants[0].url, tabId);
      const totalDurationSec = probeStats && !probeStats.isSubtitle ? probeStats.duration : 0;

      // Remove unsplit master/child placeholder entries
      if (tabMediaStore.has(tabId)) {
        const store = tabMediaStore.get(tabId);
        store.delete(manifestUrl);
        for (const v of variants) store.delete(v.url);
        for (const aUrl of audioGroups.values()) store.delete(aUrl);
      } else {
        tabMediaStore.set(tabId, new Map());
      }

      let cleanTitle = "";
      await new Promise((resolve) => {
        chrome.tabs.get(tabId, (tab) => {
          if (!chrome.runtime.lastError && tab && tab.title) {
            cleanTitle = sanitizeTabTitle(tab.title);
          }
          resolve();
        });
      });

      for (const v of variants) {
        const qLabel = formatQualityFromResolution(v.resolution, v.avgBandwidth || v.bandwidth, v.name);
        // Peak BANDWIDTH in HLS manifests typically overstates average VBR bitrate by ~1.6x; scale cleanly when AVERAGE-BANDWIDTH is absent
        const usedPeakFallback = !(v.avgBandwidth > 0) && v.bandwidth > 0;
        const rawBw = v.avgBandwidth > 0
          ? v.avgBandwidth
          : (v.bandwidth > 0 ? Math.round(Math.min(v.bandwidth, 20000000) * 0.62) : 0);
        const effBw = Number.isFinite(rawBw) && rawBw > 0 && rawBw < 100000000 ? rawBw : 0;
        const matchedAudioUrl = v.audioGroup ? (audioGroups.get(v.audioGroup) || "") : "";
        const audioBw = (matchedAudioUrl && effBw > 0) ? 128000 : 0;

        let estBytes = 0;
        if (totalDurationSec > 0 && effBw > 0) {
          estBytes = Math.round(((effBw + audioBw) * totalDurationSec) / 8);
          if (!Number.isFinite(estBytes) || estBytes > 40 * 1024 * 1024 * 1024) {
            estBytes = 0;
          }
        }

        const qTag = qLabel !== "Auto" ? `_${qLabel.replace(/[^a-zA-Z0-9]/g, "")}` : "";
        const fname = cleanTitle && !isGenericFileName(cleanTitle) ? `${cleanTitle}${qTag}.mp4` : "";

        const rec = {
          url: v.url,
          masterUrl: manifestUrl,
          audioUrl: matchedAudioUrl,
          referer: initiator || "",
          itag: 0,
          format: "MP4 (HLS)",
          quality: qLabel,
          contentType: "application/vnd.apple.mpegurl",
          contentLength: estBytes,
          isEstimated: true,
          usedPeakFallback,
          fileName: fname,
          isAudio: false,
          isManifest: true,
          durationSec: totalDurationSec,
          timestamp: Date.now()
        };

        tabMediaStore.get(tabId).set(v.url, rec);
        chrome.tabs.sendMessage(tabId, { action: "media_detected", media: rec }).catch(() => {});
      }
    } else {
      // Single media playlist (non-master): verify it is not WebVTT subtitles & compute size
      if (parsedChildPlaylists.has(tabId) && parsedChildPlaylists.get(tabId).has(manifestUrl)) {
        return;
      }
      const existingMasterVariant = tabMediaStore.get(tabId)?.get(manifestUrl);
      if (existingMasterVariant && existingMasterVariant.masterUrl) {
        return;
      }

      const stats = await analyzeMediaPlaylist(manifestUrl, tabId);
      if (!stats) return;
      if (stats.isSubtitle) {
        if (tabMediaStore.has(tabId)) {
          tabMediaStore.get(tabId).delete(manifestUrl);
        }
        return;
      }

      let estSize = stats.byteSize || 0;
      if (estSize === 0 && stats.firstSegUrl && stats.segCount > 0) {
        const probeSegUrl = stats.midSegUrl || stats.firstSegUrl;
        try {
          let segLen = 0;
          try {
            const headResp = await fetch(probeSegUrl, { method: "HEAD", credentials: "omit" });
            if (headResp && headResp.ok) {
              segLen = parseInt(headResp.headers.get("content-length") || "0", 10) || 0;
            }
          } catch (e) {}
          // Fallback: many HLS CDNs (e.g. Dramacool/megaplay) reject HEAD or require Range GET 0-0
          if (!segLen) {
            try {
              const rangeResp = await fetch(probeSegUrl, { headers: { Range: "bytes=0-0" }, credentials: "omit" });
              if (rangeResp && (rangeResp.status === 206 || rangeResp.ok)) {
                segLen = parseContentRangeTotal(rangeResp.headers.get("content-range") || "") ||
                         parseInt(rangeResp.headers.get("content-length") || "0", 10) || 0;
              }
            } catch (e) {}
          }
          // Reject corrupt/inflated proxy Content-Length (> 50 MB for a single HLS segment)
          if (Number.isFinite(segLen) && segLen > 0 && segLen < 50 * 1024 * 1024) {
            const candidate = segLen * stats.segCount;
            const maxSensible = stats.duration > 0 ? Math.round(stats.duration * 6250000) : 40 * 1024 * 1024 * 1024;
            if (candidate > 0 && candidate <= maxSensible) {
              estSize = candidate;
            }
          }
        } catch (e) {}
      }

      if (tabMediaStore.has(tabId) && tabMediaStore.get(tabId).has(manifestUrl)) {
        const existing = tabMediaStore.get(tabId).get(manifestUrl);
        if (existing.masterUrl && existing.quality && existing.quality !== "Auto") return;
        existing.format = "MP4 (HLS)";
        if (estSize > 0) existing.contentLength = estSize;
        if (stats.duration > 0) existing.durationSec = stats.duration;
        chrome.tabs.sendMessage(tabId, { action: "media_detected", media: existing }).catch(() => {});
      }
    }
  } catch (e) {
    console.warn("[DOPE Background] Failed to parse HLS manifest:", e);
  }
}

const knownHlsSegments = new Map();
const tabPageKeyMap = new Map();

function sanitizeTabTitle(rawTitle) {
  if (!rawTitle) return "";
  let t = String(rawTitle).replace(/^\(\d+\)\s*/, "").trim();
  const low = t.toLowerCase();
  if (
    !t ||
    low === "new message!" ||
    low === "new message" ||
    low.startsWith("new message") ||
    low === "just a moment..." ||
    low === "loading..." ||
    low === "youtube" ||
    low === "dailymotion" ||
    low === "dailymotion video player" ||
    low === "vubix" ||
    low === "cinetaro" ||
    low === "moviebox" ||
    low === "officialmoviebox" ||
    low === "moviesmela" ||
    low === "hindilinks4u" ||
    low === "vidstreaming" ||
    low === "404 not found"
  ) {
    return "";
  }
  t = t.replace(/\s*-\s*Watch on Vubix.*$/i, "")
       .replace(/^Watch\s+(.+?)\s+Streaming Online on Moviebox.*$/i, "$1")
       .replace(/\s*Streaming Online on Moviebox.*$/i, "")
       .replace(/\s*[-–|•]\s*(Watch Online Free in HD|Watch Online Free|Watch online|KickAssAnime|Cinetaro|video Dailymotion|Dailymotion|MovieBox|MoviesMela|HindiLinks4u|YouTube).*$/i, "")
       .replace(/\s*-\s*Dailymotion$/i, "")
       .trim();
  return cleanMediaTitle(t);
}

function getNavigationKey(urlStr) {
  try {
    const u = new URL(urlStr);
    if (u.hostname.includes("youtube.com")) {
      const v = u.searchParams.get("v");
      return u.origin + u.pathname + (v ? `?v=${v}` : "");
    }
    return u.origin + u.pathname;
  } catch (e) {
    return urlStr || "";
  }
}

chrome.tabs.onRemoved.addListener((tabId) => {
  tabMediaStore.delete(tabId);
  parsedChildPlaylists.delete(tabId);
  knownHlsSegments.delete(tabId);
  tabPageKeyMap.delete(tabId);
});

chrome.tabs.onUpdated.addListener((tabId, changeInfo, tab) => {
  if (changeInfo.url) {
    const nextKey = getNavigationKey(changeInfo.url);
    const prevKey = tabPageKeyMap.get(tabId);
    tabPageKeyMap.set(tabId, nextKey);
    if (prevKey && prevKey !== nextKey) {
      tabMediaStore.delete(tabId);
      parsedChildPlaylists.delete(tabId);
      knownHlsSegments.delete(tabId);
      chrome.tabs.sendMessage(tabId, { action: "media_reset", url: changeInfo.url }).catch(() => {});
    }
  }
  if (changeInfo.title) {
    const st = sanitizeTabTitle(changeInfo.title);
    if (st) updateRecordFileNamesForTab(tabId, st);
  }
});

// Message listener from content scripts and popup
chrome.runtime.onMessage.addListener((request, sender, sendResponse) => {
  if (request.action === "alt_key_pressed") {
    lastAltKeyTimestamp = Date.now();
    return false;
  }

  if (request.action === "show_main_app") {
    sendNativeMessage({ action: "show_main" }, (resp, err) => {
      sendResponse({ success: !err, resp });
    });
    return true;
  }

  if (request.action === "get_status" || request.action === "connect_native") {
    if (request.action === "connect_native") {
      connectNativeHost();
    }
    sendNativeMessage(
      { action: "ping", version: EXT_VERSION, client: "DOPE-Extension-MV3" },
      (resp, err) => {
        if (!err && resp && resp.status === "ok") {
          sendResponse({
            connected: true,
            appConnected: Boolean(resp.app_connected),
            appVersion: resp.version || "2.0.0",
            extVersion: EXT_VERSION,
            nativeHost: NATIVE_HOST
          });
        } else {
          sendResponse({
            connected: false,
            appConnected: false,
            extVersion: EXT_VERSION,
            error: err || "Disconnected",
            nativeHost: NATIVE_HOST
          });
        }
      }
    );
    return true;
  }

  if (request.action === "get_tab_media") {
    const explicitTabId = typeof request.tabId === "number" ? request.tabId : null;
    const tabId = explicitTabId || (sender && sender.tab && sender.tab.id);
    const respondWithTab = (tab) => {
      const cleanTabTitle = sanitizeTabTitle(tab ? tab.title : "");
      const tabUrl = (tab && tab.url) || "";
      if (tabId && tabMediaStore.has(tabId)) {
        if (cleanTabTitle) updateRecordFileNamesForTab(tabId, cleanTabTitle);
        const mediaList = Array.from(tabMediaStore.get(tabId).values()).filter((r) => {
          if (r && r.contentLength > 50 * 1024 * 1024 * 1024) r.contentLength = 0;
          return true;
        });
        sendResponse({ media: mediaList, tabTitle: cleanTabTitle, tabUrl: tabUrl });
      } else {
        sendResponse({ media: [], tabTitle: cleanTabTitle, tabUrl: tabUrl });
      }
    };

    if (!explicitTabId && sender && sender.tab) {
      respondWithTab(sender.tab);
    } else if (tabId) {
      chrome.tabs.get(tabId, (tab) => {
        respondWithTab(chrome.runtime.lastError ? null : tab);
      });
    } else {
      sendResponse({ media: [], tabTitle: "", tabUrl: "" });
    }
    return true;
  }

  if (request.action === "probe_media_size") {
    const tabId = (sender && sender.tab && sender.tab.id) || request.tabId;
    const targetUrl = request.url || "";
    if (!targetUrl || !targetUrl.startsWith("http")) {
      sendResponse({ contentLength: 0 });
      return false;
    }
    (async () => {
      try {
        const ctrl = new AbortController();
        const tid = setTimeout(() => ctrl.abort(), 5000);
        const resp = await fetch(targetUrl, {
          method: "GET",
          headers: { Range: "bytes=0-0" },
          signal: ctrl.signal
        });
        clearTimeout(tid);
        const cr = resp.headers.get("content-range");
        const cl = resp.headers.get("content-length");
        let total = cr ? parseContentRangeTotal(cr) : 0;
        if (!total && resp.status === 200 && cl) {
          total = parseInt(cl, 10) || 0;
        }
        try { ctrl.abort(); } catch (e) {}
        if (total > 0 && tabId && tabMediaStore.has(tabId)) {
          const rec = tabMediaStore.get(tabId).get(targetUrl);
          if (rec && !rec.contentLength) rec.contentLength = total;
        }
        sendResponse({ contentLength: total });
      } catch (e) {
        sendResponse({ contentLength: 0 });
      }
    })();
    return true;
  }

  if (request.action === "fetch_dailymotion_meta") {
    const tabId = (sender && sender.tab && sender.tab.id) || request.tabId;
    const videoId = (request.videoId || "").replace(/[^a-zA-Z0-9_-]/g, "");
    if (!videoId) {
      sendResponse({ success: false, media: [] });
      return false;
    }
    (async () => {
      try {
        const metaUrl = `https://www.dailymotion.com/player/metadata/video/${videoId}`;
        const resp = await fetch(metaUrl, { credentials: "include" });
        if (!resp.ok) {
          sendResponse({ success: false, media: [] });
          return;
        }
        const data = await resp.json();
        const title = sanitizeTabTitle(data.title || "");
        const autoUrl = data?.qualities?.auto?.[0]?.url || "";
        if (tabId && autoUrl) {
          if (!tabMediaStore.has(tabId)) tabMediaStore.set(tabId, new Map());
          if (!tabMediaStore.get(tabId).has(autoUrl)) {
            tabMediaStore.get(tabId).set(autoUrl, {
              url: autoUrl,
              masterUrl: autoUrl,
              audioUrl: "",
              referer: `https://www.dailymotion.com/video/${videoId}`,
              itag: 0,
              format: "HLS Stream",
              quality: "Auto",
              contentType: "application/vnd.apple.mpegurl",
              contentLength: 0,
              fileName: `${title || videoId}.mp4`,
              isAudio: false,
              isManifest: true,
              timestamp: Date.now()
            });
          }
          await parseHlsManifestAsync(autoUrl, tabId, "https://www.dailymotion.com/");
          if (title) updateRecordFileNamesForTab(tabId, title);
        }
        const mediaList = tabId && tabMediaStore.has(tabId)
          ? Array.from(tabMediaStore.get(tabId).values())
          : [];
        sendResponse({ success: Boolean(autoUrl), title, media: mediaList });
      } catch (e) {
        sendResponse({ success: false, media: [] });
      }
    })();
    return true;
  }

  if (request.action === "clear_tab_media") {
    const tid = request.tabId || (sender && sender.tab && sender.tab.id);
    if (tid) {
      tabMediaStore.delete(tid);
      parsedChildPlaylists.delete(tid);
      chrome.tabs.sendMessage(tid, { action: "media_reset" }).catch(() => {});
    }
    sendResponse({ success: true });
    return true;
  }

  if (request.action === "open_torrent" && request.source) {
    const sent = sendNativeMessage({ action: "open_torrent", source: request.source });
    sendResponse({ success: sent });
    return true;
  }

  if (request.action === "trigger_download") {
    let reqUrl = request.url || "";
    const reqPageUrl = request.pageUrl || (sender && sender.tab && sender.tab.url) || reqUrl;
    const isFbReelOrWatch = /facebook\.com\/(reel|watch|videos|share\/r|share\/v)|fb\.watch\//i.test(reqPageUrl);
    const isFbCdnChunk = /fbcdn\.net/i.test(reqUrl);
    // Route Facebook Reels/Watch through full-stream yt-dlp muxing instead of a single 579 KB DASH track chunk
    if (isFbReelOrWatch && (isFbCdnChunk || !reqUrl || reqUrl === reqPageUrl)) {
      reqUrl = reqPageUrl;
    }

    const isYt = Boolean(
      request.isYouTube ||
      reqUrl.includes("youtube.com") ||
      reqPageUrl.includes("youtube.com") ||
      reqPageUrl.includes("youtu.be")
    );
    const isMedia = Boolean(
      request.isMediaStream ||
      isYt ||
      (isFbReelOrWatch && reqUrl === reqPageUrl) ||
      request.masterUrl ||
      reqUrl.includes(".m3u8") ||
      reqUrl.includes(".m3u") ||
      reqUrl.includes(".mpd") ||
      (request.format && (request.format.includes("HLS") || request.format.includes("DASH")))
    );

    const rawTabTitle = request.title || (sender && sender.tab && sender.tab.title) || "";
    let cleanTabTitle = sanitizeTabTitle(rawTabTitle);
    if (cleanTabTitle.length > 75) cleanTabTitle = cleanTabTitle.slice(0, 75).trim();

    let finalFileName = request.fileName || "";
    if (isGenericFileName(finalFileName) || (cleanTabTitle && cleanTabTitle.length >= 3 && finalFileName.toLowerCase().startsWith("video"))) {
      if (cleanTabTitle && cleanTabTitle.length >= 3 && !isGenericFileName(cleanTabTitle)) {
        const qTag = request.quality && request.quality !== "Auto" && request.quality !== "Best Quality"
          ? `_${request.quality.replace(/[^a-zA-Z0-9]/g, "")}`
          : "";
        const ext = (request.format && request.format.toLowerCase().includes("webm")) ? "webm" :
                    (request.format && request.format.toLowerCase().includes("m4a")) ? "m4a" : "mp4";
        finalFileName = `${cleanTabTitle}${qTag}.${ext}`;
      } else if (!finalFileName || isGenericFileName(finalFileName)) {
        const reelMatch = reqPageUrl.match(/\/reel\/(\d+)/i);
        finalFileName = reelMatch ? `Facebook_Reel_${reelMatch[1]}.mp4` : "video.mp4";
      }
    }
    // Strip accidental double media extensions (e.g., .webm.mp4)
    finalFileName = finalFileName.replace(/\.(webm|mkv|m4a|ts|mp4)\.(mp4|webm|mkv)$/i, ".$2");

    const originsToQuery = new Set();
    try { if (reqPageUrl) originsToQuery.add(new URL(reqPageUrl).origin); } catch (e) {}
    try { if (reqUrl) originsToQuery.add(new URL(reqUrl).origin); } catch (e) {}

    let allCookies = [];
    let completedQueries = 0;
    let hasSent = false;

    const doSend = () => {
      if (hasSent) return;
      hasSent = true;

      const cookieStr = allCookies.map((c) => `${c.name}=${c.value}`).join("; ");
      const payload = {
        action: "download",
        url: reqUrl,
        masterUrl: request.masterUrl || "",
        audioUrl: request.audioUrl || "",
        rawStreamUrl: request.rawStreamUrl || "",
        pageUrl: reqPageUrl,
        referer: request.referer || reqPageUrl || "",
        cookies: cookieStr,
        userAgent: navigator.userAgent,
        fileName: finalFileName,
        format: request.format || "MP4",
        quality: request.quality || "",
        contentLength: request.contentLength || 0,
        itag: request.itag || 0,
        isYouTube: isYt,
        isMediaStream: isMedia
      };

      console.log("[DOPE Background] Dispatching download:", payload.fileName, payload.url);
      const sent = sendNativeMessage(payload);
      sendResponse({ success: sent });
    };

    const timer = setTimeout(doSend, 250);
    if (originsToQuery.size === 0) {
      clearTimeout(timer);
      doSend();
    } else {
      originsToQuery.forEach((origin) => {
        try {
          chrome.cookies.getAll({ url: origin }, (cookies) => {
            if (!chrome.runtime.lastError && Array.isArray(cookies)) {
              for (const c of cookies) {
                if (!allCookies.some((existing) => existing.name === c.name)) {
                  allCookies.push(c);
                }
              }
            }
            completedQueries++;
            if (completedQueries >= originsToQuery.size) {
              clearTimeout(timer);
              doSend();
            }
          });
        } catch (e) {
          completedQueries++;
          if (completedQueries >= originsToQuery.size) {
            clearTimeout(timer);
            doSend();
          }
        }
      });
    }
    return true;
  }

  if (request.action === "open_selection_dialog") {
    const cleanTitle = cleanMediaTitle(request.title || (sender && sender.tab && sender.tab.title) || "Video Stream");
    const payload = {
      action: "open_dialog",
      title: cleanTitle || "Video Stream",
      tabUrl: request.tabUrl || (sender && sender.tab && sender.tab.url) || "",
      streams: request.streams || []
    };

    const sent = sendNativeMessage(payload);
    sendResponse({ success: sent });
    return true;
  }

  sendResponse({ status: "unknown_action" });
  return true;
});

// Intercept standard browser file downloads and route to DOPE desktop engine
const interceptedDownloadIds = new Set();

if (chrome.downloads && chrome.downloads.onCreated) {
  chrome.downloads.onCreated.addListener((item) => {
    if (!item || !item.url) return;
    if (currentSettings.autoIntercept === false) return;
    if (item.byExtensionId) return;
    if (item.state && item.state !== "in_progress") return;
    if (item.startTime) {
      const startedMs = Date.parse(item.startTime);
      if (Number.isFinite(startedMs) && (Date.now() - startedMs) > 15000) {
        return; // Never replay old browser history entries on worker wake
      }
    }
    if ((Date.now() - lastAltKeyTimestamp) < 1500) {
      return; // Alt-key held: bypass DOPE capture
    }
    if (!item.url.startsWith("http://") && !item.url.startsWith("https://")) return;
    if (interceptedDownloadIds.has(item.id)) return;

    try {
      const host = new URL(item.url).hostname.toLowerCase();
      if ((currentSettings.excludedDomains || []).some((d) => host.includes(d.toLowerCase()))) {
        return;
      }
    } catch (e) {}

    interceptedDownloadIds.add(item.id);

    chrome.downloads.cancel(item.id, () => {
      chrome.downloads.erase({ id: item.id }, () => {});
    });

    let fileName = "";
    if (item.filename) {
      fileName = item.filename.split(/[\/\\]/).pop();
    }
    if (!fileName) {
      try {
        fileName = decodeURIComponent(new URL(item.url).pathname.split("/").pop());
      } catch (e) {}
    }
    if (!fileName) fileName = "download.bin";

    dispatchUrlWithCookies(item.url, fileName, item.referrer || "", "Direct", item.fileSize > 0 ? item.fileSize : 0);
  });
}

// Connect immediately whenever the MV3 service worker wakes up
loadCachedSettings();
registerContextMenus();
connectNativeHost();
