/**
 * DOPE YouTube Stream Detector (Main World Script)
 * Runs in page context with direct access to YouTube player objects,
 * network interception (fetch/XHR), and ytInitialPlayerResponse.
 */

(function () {
  "use strict";

  if (window.__DOPE_YT_DETECTOR_LOADED__) return;
  window.__DOPE_YT_DETECTOR_LOADED__ = true;

  const ITAG_MAP = {
    // Progressive (Audio + Video combined)
    18: { quality: "360p (Audio+Video)", format: "MP4", isAudio: false, progressive: true },
    22: { quality: "720p HD (Audio+Video)", format: "MP4", isAudio: false, progressive: true },

    // Adaptive Video (1080p FHD)
    299: { quality: "1080p50 FHD", format: "MP4 (AVC)", isAudio: false, progressive: false },
    303: { quality: "1080p50 FHD", format: "WebM (VP9)", isAudio: false, progressive: false },
    399: { quality: "1080p50 FHD", format: "MP4 (AV1)", isAudio: false, progressive: false },
    137: { quality: "1080p FHD", format: "MP4 (AVC)", isAudio: false, progressive: false },
    248: { quality: "1080p FHD", format: "WebM (VP9)", isAudio: false, progressive: false },

    // Adaptive Video (720p HD)
    298: { quality: "720p50 HD", format: "MP4 (AVC)", isAudio: false, progressive: false },
    302: { quality: "720p50 HD", format: "WebM (VP9)", isAudio: false, progressive: false },
    398: { quality: "720p50 HD", format: "MP4 (AV1)", isAudio: false, progressive: false },
    136: { quality: "720p HD", format: "MP4 (AVC)", isAudio: false, progressive: false },
    247: { quality: "720p HD", format: "WebM (VP9)", isAudio: false, progressive: false },

    // Adaptive Video (480p)
    135: { quality: "480p", format: "MP4 (AVC)", isAudio: false, progressive: false },
    244: { quality: "480p", format: "WebM (VP9)", isAudio: false, progressive: false },
    397: { quality: "480p", format: "MP4 (AV1)", isAudio: false, progressive: false },

    // Adaptive Video (360p)
    134: { quality: "360p", format: "MP4 (AVC)", isAudio: false, progressive: false },
    243: { quality: "360p", format: "WebM (VP9)", isAudio: false, progressive: false },
    396: { quality: "360p", format: "MP4 (AV1)", isAudio: false, progressive: false },

    // Adaptive Video (240p)
    133: { quality: "240p", format: "MP4 (AVC)", isAudio: false, progressive: false },
    242: { quality: "240p", format: "WebM (VP9)", isAudio: false, progressive: false },
    395: { quality: "240p", format: "MP4 (AV1)", isAudio: false, progressive: false },

    // Adaptive Video (144p)
    160: { quality: "144p", format: "MP4 (AVC)", isAudio: false, progressive: false },
    278: { quality: "144p", format: "WebM (VP9)", isAudio: false, progressive: false },
    394: { quality: "144p", format: "MP4 (AV1)", isAudio: false, progressive: false },

    // High Resolutions (1440p / 2160p 4K)
    271: { quality: "1440p 2K", format: "WebM (VP9)", isAudio: false, progressive: false },
    313: { quality: "2160p 4K", format: "WebM (VP9)", isAudio: false, progressive: false },

    // Adaptive Audio
    140: { quality: "Audio (128 kbps)", format: "M4A (AAC)", isAudio: true, progressive: false },
    251: { quality: "Audio (160 kbps)", format: "WebM (Opus)", isAudio: true, progressive: false },
    250: { quality: "Audio (70 kbps)", format: "WebM (Opus)", isAudio: true, progressive: false },
    249: { quality: "Audio (50 kbps)", format: "WebM (Opus)", isAudio: true, progressive: false }
  };

  const verifiedStreams = new Map();
  const playerResponsesById = new Map();
  let latestPlayerResponse = null;
  let lastLivePlaybackUrl = "";
  let lastTrackedVideoId = "";

  function getCurrentVideoId() {
    try {
      const path = window.location.pathname || "";
      if (path.startsWith("/shorts/")) {
        const m = path.match(/^\/shorts\/([A-Za-z0-9_-]{6,16})/);
        if (m) return m[1];
      }
      if (path.startsWith("/live/")) {
        const m = path.match(/^\/live\/([A-Za-z0-9_-]{6,16})/);
        if (m) return m[1];
      }
      const sp = new URLSearchParams(window.location.search);
      return sp.get("v") || "";
    } catch (e) {
      return "";
    }
  }

  function cachePlayerResponse(data) {
    if (!data || !data.streamingData) return;
    const vid = data.videoDetails && data.videoDetails.videoId ? data.videoDetails.videoId : "";
    if (!vid) return;
    playerResponsesById.set(vid, data);
    if (playerResponsesById.size > 25) {
      const oldestKey = playerResponsesById.keys().next().value;
      if (oldestKey) playerResponsesById.delete(oldestKey);
    }
  }

  function resetIfVideoChanged() {
    const curVid = getCurrentVideoId();
    if (curVid !== lastTrackedVideoId) {
      lastTrackedVideoId = curVid;
      verifiedStreams.clear();
      lastLivePlaybackUrl = "";
      latestPlayerResponse = curVid && playerResponsesById.has(curVid) ? playerResponsesById.get(curVid) : null;
      window.postMessage({ type: "DOPE_YOUTUBE_RESET", videoId: curVid }, "*");
      if (curVid) {
        setTimeout(notifyStreams, 200);
        setTimeout(notifyStreams, 800);
      }
    }
  }

  // 1. Intercept fetch() for live /videoplayback stream URLs & /youtubei/v1/player JSON
  const originalFetch = window.fetch;
  window.fetch = async function (...args) {
    try {
      const resource = args[0];
      const urlStr = typeof resource === "string" ? resource : (resource && resource.url ? resource.url : "");

      if (urlStr.includes("googlevideo.com/videoplayback")) {
        recordPlaybackUrl(urlStr);
      }

      const res = await originalFetch.apply(this, args);

      if (urlStr.includes("/youtubei/v1/player")) {
        try {
          const clone = res.clone();
          clone.json().then((data) => {
            if (data && data.streamingData) {
              const mp = document.getElementById("movie_player");
              const sp = document.getElementById("shorts-player");
              const isAd = (mp && mp.classList && mp.classList.contains("ad-showing")) ||
                           (sp && sp.classList && sp.classList.contains("ad-showing"));
              if (isAd) return;
              // Always cache by videoId (YouTube Shorts prefetches adjacent reels before scroll!)
              cachePlayerResponse(data);
              const urlVid = getCurrentVideoId();
              const respVid = data.videoDetails && data.videoDetails.videoId ? data.videoDetails.videoId : "";
              if (!urlVid || !respVid || respVid !== urlVid) return;
              latestPlayerResponse = data;
              notifyStreams();
            }
          }).catch(() => {});
        } catch (e) {}
      }

      return res;
    } catch (err) {
      return originalFetch.apply(this, args);
    }
  };

  // 2. Intercept XMLHttpRequest for live /videoplayback stream URLs
  const originalXhrOpen = XMLHttpRequest.prototype.open;
  XMLHttpRequest.prototype.open = function (method, url, ...rest) {
    if (typeof url === "string" && url.includes("googlevideo.com/videoplayback")) {
      recordPlaybackUrl(url);
    }
    return originalXhrOpen.call(this, method, url, ...rest);
  };

  function recordPlaybackUrl(urlStr) {
    try {
      const path = window.location.pathname;
      if (!path.startsWith("/watch") && !path.startsWith("/shorts") && !path.startsWith("/live")) {
        return;
      }
      const mp = document.getElementById("movie_player");
      if (mp && mp.classList && mp.classList.contains("ad-showing")) {
        return;
      }

      const u = new URL(urlStr);
      const itagStr = u.searchParams.get("itag");
      if (!itagStr) return;
      const itag = parseInt(itagStr, 10);

      // Strip byte range and chunk-specific buffer params
      u.searchParams.delete("range");
      u.searchParams.delete("rn");
      u.searchParams.delete("rbuf");
      u.searchParams.delete("sq");
      u.searchParams.delete("ump");
      const cleanUrl = u.toString();

      lastLivePlaybackUrl = cleanUrl;
      const clen = parseInt(u.searchParams.get("clen") || "0", 10);

      verifiedStreams.set(itag, {
        itag: itag,
        url: cleanUrl,
        contentLength: clen,
        timestamp: Date.now()
      });

      setTimeout(notifyStreams, 60);
    } catch (e) {}
  }

  function isValidResponseForCurrentVideo(pr) {
    if (!pr || !pr.streamingData) return false;
    const urlVid = getCurrentVideoId();
    const respVid = pr.videoDetails && pr.videoDetails.videoId ? pr.videoDetails.videoId : "";
    if (!urlVid) return false;
    if (!respVid || respVid !== urlVid) return false;
    return true;
  }

  function getPlayerResponse() {
    resetIfVideoChanged();
    const curVid = getCurrentVideoId();
    if (!curVid) return null;

    const isShorts = (window.location.pathname || "").startsWith("/shorts/");
    const activePlayer = isShorts
      ? document.getElementById("shorts-player")
      : document.getElementById("movie_player");
    const isAdPlaying = Boolean(activePlayer && activePlayer.classList && activePlayer.classList.contains("ad-showing"));

    if (isValidResponseForCurrentVideo(latestPlayerResponse)) {
      return latestPlayerResponse;
    } else if (latestPlayerResponse) {
      latestPlayerResponse = null;
    }

    if (playerResponsesById.has(curVid)) {
      const cached = playerResponsesById.get(curVid);
      if (isValidResponseForCurrentVideo(cached)) {
        latestPlayerResponse = cached;
        return cached;
      }
    }

    if (!isAdPlaying && activePlayer && typeof activePlayer.getPlayerResponse === "function") {
      try {
        const pr = activePlayer.getPlayerResponse();
        if (isValidResponseForCurrentVideo(pr)) {
          cachePlayerResponse(pr);
          latestPlayerResponse = pr;
          return pr;
        }
      } catch (e) {}
    }

    if (isShorts) {
      try {
        const activeReel = document.querySelector("ytd-reel-video-renderer[is-active]");
        if (activeReel && activeReel.data && isValidResponseForCurrentVideo(activeReel.data.playerResponse)) {
          cachePlayerResponse(activeReel.data.playerResponse);
          latestPlayerResponse = activeReel.data.playerResponse;
          return activeReel.data.playerResponse;
        }
      } catch (e) {}
    }

    if (isValidResponseForCurrentVideo(window.ytInitialPlayerResponse)) {
      cachePlayerResponse(window.ytInitialPlayerResponse);
      return window.ytInitialPlayerResponse;
    }

    if (!isShorts) {
      const flexy = document.querySelector("ytd-watch-flexy");
      if (flexy && isValidResponseForCurrentVideo(flexy.playerData)) {
        return flexy.playerData;
      }
    }

    return null;
  }

  function extractStreams() {
    const pr = getPlayerResponse();
    if (!pr) return { title: "", videoId: "", streams: [] };
    const details = (pr && pr.videoDetails) || {};
    const title = details.title || document.title.replace(/ - YouTube$/, "").replace(/^\(\d+\)\s*/, "") || "YouTube_Video";
    const videoId = details.videoId || "";
    const cleanTitle = title.replace(/[/\\?%*:|"<>]/g, "_").trim();

    const streams = [];
    const addedItags = new Set();

    const addStream = (itag, fallbackUrl, formatInfo, size, isProg) => {
      if (addedItags.has(itag)) return;
      addedItags.add(itag);

      let activeUrl = fallbackUrl || "";
      let finalSize = size;

      if (verifiedStreams.has(itag)) {
        const ver = verifiedStreams.get(itag);
        activeUrl = ver.url;
        if (!finalSize && ver.contentLength) finalSize = ver.contentLength;
      }

      // If no verified URL for this itag yet, but we have a live playback URL from current session
      if (!activeUrl && lastLivePlaybackUrl) {
        try {
          const u = new URL(lastLivePlaybackUrl);
          u.searchParams.set("itag", itag.toString());
          activeUrl = u.toString();
        } catch (e) {}
      }

      const info = ITAG_MAP[itag] || formatInfo || {
        quality: `${itag}p`,
        format: "MP4",
        isAudio: false,
        progressive: isProg
      };

      const ext = info.isAudio ? (info.format.includes("M4A") ? "m4a" : "webm") : (info.format.includes("MP4") ? "mp4" : "webm");
      const cleanQuality = (info.quality || "").replace(/\s+/g, "_");

      streams.push({
        url: activeUrl,
        needsFetch: !verifiedStreams.has(itag),
        itag: itag,
        quality: info.quality,
        format: info.format,
        contentLength: finalSize,
        fileName: `${cleanTitle}_${cleanQuality}.${ext}`,
        isAudio: info.isAudio,
        progressive: info.progressive,
        videoId: videoId
      });
    };

    let bestAudioSize = 0;
    if (pr && pr.streamingData && Array.isArray(pr.streamingData.adaptiveFormats)) {
      const lengthSec = parseFloat(details.lengthSeconds || "0");
      for (const fmt of pr.streamingData.adaptiveFormats) {
        const isAud = (fmt.mimeType && fmt.mimeType.includes("audio")) || fmt.audioQuality !== undefined;
        if (isAud) {
          let sz = fmt.contentLength ? parseInt(fmt.contentLength, 10) : 0;
          if (!sz && fmt.bitrate && lengthSec > 0) {
            sz = Math.round((fmt.bitrate * lengthSec) / 8);
          }
          if (sz > bestAudioSize) bestAudioSize = sz;
        }
      }
    }

    if (pr && pr.streamingData) {
      const streamingData = pr.streamingData;
      const lengthSec = parseFloat(details.lengthSeconds || "0");

      // 1. Progressive formats (Audio + Video combined)
      if (Array.isArray(streamingData.formats)) {
        for (const fmt of streamingData.formats) {
          let directUrl = fmt.url || "";
          if (!directUrl && (fmt.signatureCipher || fmt.cipher)) {
            const cipher = fmt.signatureCipher || fmt.cipher;
            const sp = new URLSearchParams(cipher);
            const u = sp.get("url");
            if (u) directUrl = decodeURIComponent(u);
          }
          let size = fmt.contentLength ? parseInt(fmt.contentLength, 10) : 0;
          if (!size && fmt.bitrate && lengthSec > 0) {
            size = Math.round((fmt.bitrate * lengthSec) / 8);
          }
          addStream(fmt.itag, directUrl, ITAG_MAP[fmt.itag], size, true);
        }
      }

      // 2. Adaptive formats (1080p, 720p, 480p, 360p, 240p, 144p, Audio)
      if (Array.isArray(streamingData.adaptiveFormats)) {
        for (const fmt of streamingData.adaptiveFormats) {
          let directUrl = fmt.url || "";
          if (!directUrl && (fmt.signatureCipher || fmt.cipher)) {
            const cipher = fmt.signatureCipher || fmt.cipher;
            const sp = new URLSearchParams(cipher);
            const u = sp.get("url");
            if (u) directUrl = decodeURIComponent(u);
          }
          let size = fmt.contentLength ? parseInt(fmt.contentLength, 10) : 0;
          if (!size && fmt.bitrate && lengthSec > 0) {
            size = Math.round((fmt.bitrate * lengthSec) / 8);
          }

          let formatInfo = ITAG_MAP[fmt.itag];
          if (!formatInfo) {
            const isAudio = (fmt.mimeType && fmt.mimeType.includes("audio")) || (fmt.audioQuality !== undefined);
            const qualityStr = fmt.qualityLabel || (isAudio ? (fmt.audioBitrate ? `Audio (${fmt.audioBitrate}k)` : "Audio") : `${fmt.height || fmt.quality || fmt.itag}p`);
            const formatStr = isAudio ? (fmt.mimeType && fmt.mimeType.includes("webm") ? "WebM (Opus)" : "M4A (AAC)") : (fmt.mimeType && fmt.mimeType.includes("webm") ? "WebM (VP9)" : "MP4");
            formatInfo = { quality: qualityStr, format: formatStr, isAudio: isAudio, progressive: false };
          }

          // Adaptive video downloads include the best matching audio track
          const totalMuxedSize = (!formatInfo.isAudio && size > 0 && bestAudioSize > 0) ? (size + bestAudioSize) : size;
          addStream(fmt.itag, directUrl, formatInfo, totalMuxedSize, false);
        }
      }

      // 3. HLS Master Playlist if available
      if (streamingData.hlsManifestUrl) {
        streams.unshift({
          url: streamingData.hlsManifestUrl,
          itag: 0,
          quality: "HLS Master Stream",
          format: "HLS (m3u8)",
          contentLength: 0,
          fileName: `${cleanTitle}_Master.m3u8`,
          isAudio: false,
          progressive: false,
          isHls: true,
          videoId: videoId
        });
      }
    }

    // Include any verified stream captured from player network traffic
    for (const [itag, ver] of verifiedStreams.entries()) {
      if (!addedItags.has(itag)) {
        addStream(itag, ver.url, ITAG_MAP[itag], ver.contentLength, itag === 18 || itag === 22);
      }
    }

    return {
      title: title,
      cleanTitle: cleanTitle,
      videoId: videoId,
      streams: streams
    };
  }

  function notifyStreams() {
    const data = extractStreams();
    if (data && data.streams && data.streams.length > 0) {
      window.postMessage({
        type: "DOPE_YOUTUBE_STREAMS",
        payload: data
      }, "*");
    }
  }

  // Hook YouTube SPA navigation, Shorts history.replaceState scrolling, and player events
  const origPushState = history.pushState;
  history.pushState = function (...args) {
    const ret = origPushState.apply(this, args);
    setTimeout(resetIfVideoChanged, 50);
    return ret;
  };
  const origReplaceState = history.replaceState;
  history.replaceState = function (...args) {
    const ret = origReplaceState.apply(this, args);
    setTimeout(resetIfVideoChanged, 50);
    return ret;
  };
  setInterval(resetIfVideoChanged, 450);

  window.addEventListener("yt-navigate-start", () => {
    lastTrackedVideoId = "";
    verifiedStreams.clear();
    latestPlayerResponse = null;
    lastLivePlaybackUrl = "";
    window.postMessage({ type: "DOPE_YOUTUBE_RESET" }, "*");
  });

  window.addEventListener("yt-navigate-finish", () => {
    lastTrackedVideoId = getCurrentVideoId();
    verifiedStreams.clear();
    latestPlayerResponse = lastTrackedVideoId && playerResponsesById.has(lastTrackedVideoId)
      ? playerResponsesById.get(lastTrackedVideoId)
      : null;
    lastLivePlaybackUrl = "";
    window.postMessage({ type: "DOPE_YOUTUBE_RESET", videoId: lastTrackedVideoId }, "*");
    setTimeout(notifyStreams, 300);
    setTimeout(notifyStreams, 1000);
    setTimeout(notifyStreams, 2200);
  });

  window.addEventListener("yt-player-updated", () => {
    notifyStreams();
  });

  window.addEventListener("message", (e) => {
    if (e.data && e.data.type === "DOPE_QUERY_YOUTUBE_STREAMS") {
      notifyStreams();
    }
  });

  // Initial scanning passes
  if (document.readyState === "complete" || document.readyState === "interactive") {
    setTimeout(notifyStreams, 500);
    setTimeout(notifyStreams, 1500);
    setTimeout(notifyStreams, 3000);
  } else {
    document.addEventListener("DOMContentLoaded", () => {
      setTimeout(notifyStreams, 600);
    });
  }
})();
