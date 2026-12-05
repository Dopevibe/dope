/**
 * DOPE Floating Video Overlay Content Script
 * Detects active HTML5 video players across top-level tabs and embed iframes,
 * displays clean graphite quality/format/size controls, and dispatches to DOPE desktop.
 */

(function () {
  "use strict";

  if (window.__DOPE_OVERLAY_INJECTED__) return;
  window.__DOPE_OVERLAY_INJECTED__ = true;

  const LOGO_SVG = `
    <svg class="dope-logo-icon" viewBox="0 0 24 24" fill="none" xmlns="http://www.w3.org/2000/svg">
      <path d="M12 4V14M12 14L8 10M12 14L16 10" stroke="#60a5fa" stroke-width="2.2" stroke-linecap="round" stroke-linejoin="round"/>
      <path d="M4 17V18C4 19.1046 4.89543 20 6 20H18C19.1046 20 20 19.1046 20 18V17" stroke="#e5e7eb" stroke-width="2" stroke-linecap="round"/>
    </svg>
  `;

  const CHEVRON_SVG = `
    <svg class="dope-chevron" viewBox="0 0 10 6" xmlns="http://www.w3.org/2000/svg">
      <path d="M1 1L5 5L9 1" stroke="currentColor" stroke-width="1.5" stroke-linecap="round" stroke-linejoin="round"/>
    </svg>
  `;

  let settings = {
    enableFloatingButton: true,
    excludedDomains: [],
    buttonPosition: "top-right",
    overlayDragOffset: { dx: 0, dy: 0 }
  };

  const trackedVideos = new Map();
  const dismissedVideos = new WeakSet();
  let detectedStreams = [];
  let pageVideoTitle = "";
  let backgroundTabTitle = "";
  let backgroundTabUrl = "";

  window.addEventListener("keydown", (e) => {
    if (e.altKey) {
      try { chrome.runtime.sendMessage({ action: "alt_key_pressed" }).catch(() => {}); } catch (err) {}
    }
  }, { passive: true });

  chrome.storage.local.get(settings, (loaded) => {
    settings = { ...settings, ...loaded };
    if (isDomainExcluded()) return;
    initDetector();
  });

  chrome.storage.onChanged.addListener((changes, areaName) => {
    if (areaName !== "local") return;
    if (changes.enableFloatingButton) {
      settings.enableFloatingButton = changes.enableFloatingButton.newValue !== false;
      updateAllPositions();
    }
    if (changes.excludedDomains) {
      settings.excludedDomains = changes.excludedDomains.newValue || [];
    }
  });

  function isDomainExcluded() {
    const host = window.location.hostname.toLowerCase();
    return settings.excludedDomains.some((d) => host.includes(d.toLowerCase()));
  }

  function cleanTitleText(raw) {
    if (!raw) return "";
    return raw
      .replace(/^\(\d+\)\s*/, "")
      .replace(/^(KickAssAnime|KAA|Dramacool|Vubix|Cinetaro|MovieBox|MoviesMela|HindiLinks4u)\s*[-–|•:]\s*/i, "")
      .replace(/\s*[-–|•]\s*(Watch Online Free in HD|Watch Online Free|Watch online|Watch on Vubix Anime|Watch|Full Movie|From Player 2 Below|From Player|KickAssAnime|Dramacool|KAA|Vubix|Cinetaro|MovieBox|MoviesMela|HindiLinks4u|YouTube|video Dailymotion|Dailymotion|Facebook|GNN|HD).*$/i, "")
      .replace(/\s*[-–|•]\s*(Cat player|3rd Player|Server \d+|VidStreaming|VidStreaming Player).*$/i, "")
      .replace(/[/\\?%*:|"<>~#]/g, "_")
      .replace(/\s+/g, " ")
      .trim();
  }

  function isGenericTitle(title) {
    if (!title) return true;
    const low = title.trim().toLowerCase();
    return (
      low === "video" ||
      low === "index" ||
      low === "youtube" ||
      low === "facebook" ||
      low === "home _ x" ||
      low === "home / x" ||
      low === "x" ||
      low === "twitter" ||
      low === "instagram" ||
      low === "dailymotion video player" ||
      low === "new message!" ||
      low === "new message" ||
      low.startsWith("new message") ||
      low === "just a moment..." ||
      low === "loading..." ||
      low === "404 not found" ||
      low.includes("cat player") ||
      low.includes("3rd player") ||
      low.includes("vidstreaming") ||
      low.startsWith("player") ||
      low.startsWith("embed")
    );
  }

  function extractDomTitleForVideo(video) {
    const host = window.location.hostname.toLowerCase();
    // X.com / Twitter: extract @handle + tweet caption directly from containing <article>
    if (host.includes("x.com") || host.includes("twitter.com")) {
      const article = video ? video.closest("article[data-testid='tweet']") : document.querySelector("article[data-testid='tweet']");
      if (article) {
        const userEl = article.querySelector("[data-testid='User-Name']");
        const handleMatch = userEl ? (userEl.textContent || "").match(/@[A-Za-z0-9_]+/) : null;
        const handle = handleMatch ? handleMatch[0] : "";
        const tweetText = (article.querySelector("[data-testid='tweetText']")?.textContent || "").replace(/\s+/g, " ").trim();
        const combined = [handle, tweetText].filter(Boolean).join(" - ");
        if (combined.length >= 3) return cleanTitleText(combined).slice(0, 72).trim();
      }
    }
    // Facebook Reels & Watch: extract creator + caption text from active dialog/reel container
    if (host.includes("facebook.com")) {
      const container = (video && (video.closest("[role='dialog']") || video.closest("[role='article']") || video.closest("[role='main']"))) || document.body;
      if (container) {
        const creator = (container.querySelector("h2 a, h3 a, a[role='link'] strong, strong a")?.textContent || "").replace(/\s+/g, " ").trim();
        const caption = (container.querySelector("[data-ad-comet-preview='message'], [dir='auto'] span")?.textContent || "").replace(/\s+/g, " ").trim();
        const parts = [];
        if (creator && creator.toLowerCase() !== "facebook" && creator.length < 40) parts.push(creator);
        if (caption && caption.toLowerCase() !== "facebook" && caption !== creator) parts.push(caption.slice(0, 52));
        const combined = parts.join(" - ");
        if (combined.length >= 3) return cleanTitleText(combined).slice(0, 72).trim();
      }
      const reelMatch = window.location.pathname.match(/\/reel\/(\d+)/i);
      if (reelMatch) return `Facebook Reel ${reelMatch[1]}`;
    }
    // Instagram Feed & Reels: extract @handle + caption from containing <article> instead of generic "video"
    if (host.includes("instagram.com")) {
      const container = (video && (video.closest("article") || video.closest("[role='dialog']") || video.closest("main"))) || document.body;
      if (container) {
        const handleEl = container.querySelector("header a[href^='/'], a[href^='/'][role='link'] span, h2 a");
        const handle = (handleEl?.textContent || "").replace(/\s+/g, " ").trim();
        const capEl = container.querySelector("h1, span[dir='auto'] > span, ul li span");
        const cap = (capEl?.textContent || "").replace(/\s+/g, " ").trim();
        const parts = [];
        if (handle && handle.toLowerCase() !== "instagram" && handle.length < 36) parts.push(handle);
        if (cap && cap !== handle && !cap.toLowerCase().includes("instagram")) parts.push(cap.slice(0, 50));
        const combined = parts.join(" - ");
        if (combined.length >= 3) return cleanTitleText(combined).slice(0, 72).trim();
      }
      const reelMatch = window.location.pathname.match(/\/(?:reel|p)\/([A-Za-z0-9_-]+)/i);
      if (reelMatch) return `Instagram_${reelMatch[1]}`;
    }
    // LinkedIn Feed & Posts: extract post author + first words instead of "Feed _ LinkedIn"
    if (host.includes("linkedin.com")) {
      const post = (video && (video.closest(".feed-shared-update-v2, article, [data-urn]") || video.closest("main"))) || document.body;
      if (post) {
        const author = (post.querySelector(".update-components-actor__name span[aria-hidden='true'], .update-components-actor__title span[aria-hidden='true'], a[href*='/in/'] span")?.textContent || "").replace(/\s+/g, " ").trim();
        const snippet = (post.querySelector(".feed-shared-update-v2__description, .update-components-text")?.textContent || "").replace(/\s+/g, " ").trim();
        const parts = [];
        if (author && author.length < 44) parts.push(author);
        if (snippet && snippet !== author) parts.push(snippet.slice(0, 48));
        const combined = parts.join(" - ");
        if (combined.length >= 3) return cleanTitleText(combined).slice(0, 72).trim();
      }
    }
    // YouTube Shorts: extract active reel title directly from active reel renderer if detector is still loading
    if (host.includes("youtube.com") && window.location.pathname.startsWith("/shorts/")) {
      const activeReel = (video && video.closest("ytd-reel-video-renderer")) || document.querySelector("ytd-reel-video-renderer[is-active]");
      if (activeReel) {
        const t = (activeReel.querySelector("h2.title yt-formatted-string, .ytShortsVideoTitleViewModelShortsVideoTitle, h2")?.textContent || "").replace(/\s+/g, " ").trim();
        if (t && t.length >= 2) return cleanTitleText(t).slice(0, 75).trim();
      }
    }
    return "";
  }

  function getResolvedTitle(video = null) {
    const domSpecific = extractDomTitleForVideo(video);
    if (domSpecific && !isGenericTitle(domSpecific)) return domSpecific;

    const ogTitle = window === window.top
      ? (document.querySelector('meta[property="og:title"]')?.content || "")
      : "";
    const h1Title = window === window.top
      ? (document.querySelector("h1")?.textContent || "")
      : "";
    const isYt = location.hostname.includes("youtube.com");
    const candidates = isYt
      ? [pageVideoTitle, backgroundTabTitle, window === window.top ? document.title : ""]
      : [pageVideoTitle, backgroundTabTitle, ogTitle, h1Title, window === window.top ? document.title : ""];
    for (const c of candidates) {
      const cleaned = cleanTitleText(c);
      if (cleaned && !isGenericTitle(cleaned)) {
        return cleaned.slice(0, 75).trim();
      }
    }
    const fallbackDoc = cleanTitleText(document.title);
    if (fallbackDoc && !isGenericTitle(fallbackDoc)) return fallbackDoc.slice(0, 75).trim();
    return cleanTitleText(h1Title).slice(0, 75).trim() || "video";
  }

  function shouldTrackVideo(video) {
    if (!video || !document.contains(video) || dismissedVideos.has(video)) return false;
    const style = window.getComputedStyle(video);
    if (style.display === "none" || style.visibility === "hidden") {
      return false;
    }
    const rect = video.getBoundingClientRect();
    const scrollX = window.pageXOffset || document.documentElement.scrollLeft || 0;
    const scrollY = window.pageYOffset || document.documentElement.scrollTop || 0;
    if (rect.width < 160 || rect.height < 100 || (rect.right + scrollX) <= 0 || (rect.left + scrollX) < -200 || (rect.top + scrollY) < -200) {
      return false;
    }

    const host = window.location.hostname.toLowerCase();
    const path = window.location.pathname.toLowerCase();
    if (host.includes("youtube.com") || host.includes("youtu.be")) {
      if (!path.startsWith("/watch") && !path.startsWith("/shorts") && !path.startsWith("/live")) {
        return false;
      }
      if (video.closest("ytd-thumbnail, ytd-video-preview, #video-preview")) {
        return false;
      }
      if (!video.closest("#movie_player, ytd-player, ytd-reel-video-renderer, .html5-video-player")) {
        return false;
      }
    }

    // Block overlays on unclicked Facebook Home Feed Reels carousel cards; allow opened Reels/Watch/Videos or large active post players
    if (host.includes("facebook.com")) {
      const isOpenedMediaRoute = path.includes("/reel/") || path.includes("/watch") || path.includes("/videos/") || path.includes("/share/r/") || path.includes("/share/v/");
      if (!isOpenedMediaRoute) {
        if (video.closest('[aria-label*="Reels" i], [aria-label*="Stories" i], [data-pagelet*="Reel" i]')) {
          return false;
        }
        // On the home feed, only track a full-size video that is actually playing
        if (rect.width < 320 || rect.height < 200 || (video.paused && video.currentTime === 0)) {
          return false;
        }
      }
    }
    return true;
  }

  function initDetector() {
    if (!settings.enableFloatingButton) return;

    scanForVideos();

    const observer = new MutationObserver((mutations) => {
      let shouldScan = false;
      for (const m of mutations) {
        if (m.addedNodes.length > 0 || m.removedNodes.length > 0) {
          shouldScan = true;
          break;
        }
      }
      if (shouldScan) scanForVideos();
    });

    observer.observe(document.documentElement || document.body, {
      childList: true,
      subtree: true
    });

    window.addEventListener("yt-navigate-finish", () => {
      detectedStreams = [];
      pageVideoTitle = "";
      backgroundTabTitle = "";
      setTimeout(scanForVideos, 400);
      setTimeout(queryStreamsFromPage, 800);
      setTimeout(queryStreamsFromBackground, 900);
    });

    window.addEventListener("popstate", () => {
      setTimeout(scanForVideos, 500);
      setTimeout(queryStreamsFromPage, 900);
      setTimeout(queryStreamsFromBackground, 1000);
    });

    window.addEventListener("scroll", updateAllPositions, { passive: true });
    window.addEventListener("resize", updateAllPositions, { passive: true });
    document.addEventListener("fullscreenchange", handleFullscreenChange);
    document.addEventListener("webkitfullscreenchange", handleFullscreenChange);

    // Periodic visibility re-check for dynamic SPAs where <video> resizes after initial mount
    setInterval(scanForVideos, 1500);

    // Listen for main-world youtube_detector.js stream responses
    window.addEventListener("message", (event) => {
      if (event.data && event.data.type === "DOPE_YOUTUBE_RESET") {
        detectedStreams = [];
        pageVideoTitle = "";
        window.__dopeProbedSizes = {};
        updateAllDropdowns();
        return;
      }
      if (event.data && event.data.type === "DOPE_YOUTUBE_STREAMS" && event.data.payload) {
        const payload = event.data.payload;
        // Strict videoId match: prevents stale /watch or prefetched adjacent /shorts/ streams from ever polluting the active Short!
        let activeYtId = "";
        try {
          const p = window.location.pathname || "";
          if (p.startsWith("/shorts/")) {
            const m = p.match(/^\/shorts\/([A-Za-z0-9_-]{6,16})/);
            if (m) activeYtId = m[1];
          } else if (p.startsWith("/live/")) {
            const m = p.match(/^\/live\/([A-Za-z0-9_-]{6,16})/);
            if (m) activeYtId = m[1];
          } else {
            activeYtId = new URLSearchParams(window.location.search).get("v") || "";
          }
        } catch (e) {}
        if (activeYtId && payload.videoId && payload.videoId !== activeYtId) {
          return;
        }
        if (payload.title) pageVideoTitle = payload.title;
        if (Array.isArray(payload.streams)) {
          // Drop streams belonging to any different YouTube videoId
          if (activeYtId) {
            detectedStreams = detectedStreams.filter((s) => !s.videoId || s.videoId === activeYtId);
          }
          mergeStreams(payload.streams);
          updateAllDropdowns();
        }
      }
    });

    queryStreamsFromBackground();

    chrome.runtime.onMessage.addListener((msg) => {
      if (msg.action === "media_reset") {
        detectedStreams = [];
        pageVideoTitle = "";
        backgroundTabTitle = "";
        window.__dopeDmFetched = {};
        window.__dopeProbedSizes = {};
        updateAllDropdowns();
        return;
      }
      if (msg.action === "media_detected" && msg.media) {
        if (msg.tabTitle) backgroundTabTitle = msg.tabTitle;
        mergeStreams([msg.media]);
        updateAllDropdowns();
      }
    });

    queryStreamsFromPage();
  }

  function queryStreamsFromPage() {
    window.postMessage({ type: "DOPE_QUERY_YOUTUBE_STREAMS" }, "*");
  }

  function queryStreamsFromBackground() {
    try {
      chrome.runtime.sendMessage({ action: "get_tab_media" }, (res) => {
        if (chrome.runtime.lastError || !res) return;
        if (res.tabTitle) backgroundTabTitle = res.tabTitle;
        if (res.tabUrl) backgroundTabUrl = res.tabUrl;
        if (Array.isArray(res.media)) {
          mergeStreams(res.media);
          updateAllDropdowns();
        }
      });
    } catch (e) {}
  }

  function mergeStreams(newStreams) {
    for (const s of newStreams) {
      if (!s) continue;
      const sMaster = s.masterUrl || "";
      const idx = detectedStreams.findIndex((existing) => {
        if (s.itag && existing.itag && s.itag === existing.itag) return true;
        if (s.url && existing.url && s.url.length > 5 && s.url === existing.url) return true;
        // NEVER collapse variants belonging to DIFFERENT master playlists (prevents X.com feed mixing!)
        const eMaster = existing.masterUrl || "";
        if (sMaster && eMaster && sMaster !== eMaster) return false;
        if (s.quality && existing.quality && s.quality === existing.quality && s.format === existing.format && sMaster === eMaster) return true;
        return false;
      });

      if (idx >= 0) {
        const bestUrl = (s.url && s.url.length > 0) ? s.url : (detectedStreams[idx].url || "");
        const bestMaster = (s.masterUrl && s.masterUrl.length > 0) ? s.masterUrl : (detectedStreams[idx].masterUrl || "");
        const bestSize = (s.contentLength && s.contentLength > 0) ? s.contentLength : (detectedStreams[idx].contentLength || 0);
        detectedStreams[idx] = {
          ...detectedStreams[idx],
          ...s,
          url: bestUrl,
          masterUrl: bestMaster,
          contentLength: bestSize
        };
      } else {
        detectedStreams.push(s);
      }
    }

    // Remove placeholder manifest entry if parsed variants are present
    const hasParsedVariants = detectedStreams.some((s) => s.masterUrl && s.masterUrl.length > 0);
    if (hasParsedVariants) {
      detectedStreams = detectedStreams.filter((s) => !(s.isManifest && !s.masterUrl && s.quality === "Auto"));
    }

    detectedStreams.sort((a, b) => {
      const getPrio = (item) => {
        const q = (item.quality || "").toLowerCase();
        if (q.includes("2160") || q.includes("4k")) return 100;
        if (q.includes("1440") || q.includes("2k")) return 90;
        if (q.includes("1080")) return 80;
        if (q.includes("720")) return 70;
        if (q.includes("480")) return 60;
        if (q.includes("360")) return 50;
        if (q.includes("240")) return 40;
        if (q.includes("144")) return 30;
        if (item.isAudio || q.includes("audio")) return 20;
        return 10;
      };
      return getPrio(b) - getPrio(a);
    });
  }

  function scanForVideos() {
    if (!settings.enableFloatingButton || isDomainExcluded()) {
      for (const [video, data] of trackedVideos.entries()) {
        if (data.container && data.container.parentNode) data.container.parentNode.removeChild(data.container);
        if (data.resizeObserver) data.resizeObserver.disconnect();
        trackedVideos.delete(video);
      }
      return;
    }

    const videos = document.querySelectorAll("video");
    videos.forEach((video) => {
      const trackable = shouldTrackVideo(video);
      if (trackable) {
        const vSrc = video.currentSrc || video.src;
        if (
          vSrc &&
          vSrc.startsWith("http") &&
          !vSrc.includes(".m3u8") &&
          !vSrc.includes(".mpd") &&
          !vSrc.includes("googlevideo.com") &&
          !vSrc.includes("youtube.com") &&
          !vSrc.includes("dailymotion.com")
        ) {
          if (!window.__dopeProbedSizes) window.__dopeProbedSizes = new Set();
          if (!window.__dopeProbedSizes.has(vSrc)) {
            window.__dopeProbedSizes.add(vSrc);
            chrome.runtime.sendMessage(
              { action: "probe_media_size", url: vSrc, referer: backgroundTabUrl || window.location.href },
              (res) => {
                if (chrome.runtime.lastError || !res || !(res.contentLength > 0)) return;
                mergeStreams([
                  {
                    url: vSrc,
                    format: "MP4",
                    quality: "Auto",
                    contentLength: res.contentLength,
                    referer: window.location.href,
                    isMediaStream: false
                  }
                ]);
                updateAllDropdowns();
              }
            );
          }
        }
      }
      if (trackable && !trackedVideos.has(video)) {
        attachOverlay(video);
      } else if (!trackable && trackedVideos.has(video)) {
        const data = trackedVideos.get(video);
        if (data.container && data.container.parentNode) {
          data.container.parentNode.removeChild(data.container);
        }
        if (data.resizeObserver) data.resizeObserver.disconnect();
        trackedVideos.delete(video);
      }
    });

    for (const [video, data] of trackedVideos.entries()) {
      if (!document.contains(video)) {
        if (data.container && data.container.parentNode) {
          data.container.parentNode.removeChild(data.container);
        }
        if (data.resizeObserver) data.resizeObserver.disconnect();
        trackedVideos.delete(video);
      }
    }
  }

  function attachOverlay(video) {
    if (trackedVideos.has(video)) return;

    const overlay = document.createElement("div");
    overlay.className = "dope-video-overlay-container";
    overlay.setAttribute("data-dope-target", "true");

    const btn = document.createElement("button");
    btn.className = "dope-video-overlay-btn";
    btn.type = "button";
    const iconUrl = (typeof chrome !== "undefined" && chrome.runtime && chrome.runtime.getURL)
      ? chrome.runtime.getURL("icons/icon32.png")
      : "";
    const emblemHtml = iconUrl
      ? `<span class="dope-pill-emblem"><img class="dope-pill-logo-img" src="${iconUrl}" alt="" draggable="false" /></span>`
      : `<span class="dope-pill-emblem">${LOGO_SVG}</span>`;
    btn.innerHTML = `<span class="dope-btn-main-part">${emblemHtml}<span class="dope-btn-label">Download video</span></span><span class="dope-btn-divider" aria-hidden="true"></span><span class="dope-btn-chevron-part">${CHEVRON_SVG}</span><span class="dope-dismiss-btn" aria-label="Hide button">&times;</span>`;

    const dropdown = document.createElement("div");
    dropdown.className = "dope-quality-dropdown";

    overlay.appendChild(btn);
    overlay.appendChild(dropdown);
    document.body.appendChild(overlay);

    const data = {
      container: overlay,
      button: btn,
      dropdown: dropdown,
      video: video,
      dragOffset: {
        dx: (settings.overlayDragOffset && Number.isFinite(settings.overlayDragOffset.dx)) ? settings.overlayDragOffset.dx : 0,
        dy: (settings.overlayDragOffset && Number.isFinite(settings.overlayDragOffset.dy)) ? settings.overlayDragOffset.dy : 0
      },
      resizeObserver: null
    };

    trackedVideos.set(video, data);

    // IDM-style smooth drag (> 5px drag threshold keeps clicks clean) + dismiss button
    let isDragging = false;
    let didDrag = false;
    let startX = 0, startY = 0, origDx = 0, origDy = 0;

    btn.addEventListener("pointerdown", (e) => {
      if (e.button !== 0) return;
      if (e.target && e.target.classList && e.target.classList.contains("dope-dismiss-btn")) return;
      isDragging = true;
      didDrag = false;
      startX = e.clientX;
      startY = e.clientY;
      origDx = data.dragOffset.dx;
      origDy = data.dragOffset.dy;
      try { btn.setPointerCapture(e.pointerId); } catch (err) {}
    });

    btn.addEventListener("pointermove", (e) => {
      if (!isDragging) return;
      const moveX = e.clientX - startX;
      const moveY = e.clientY - startY;
      if (!didDrag && Math.hypot(moveX, moveY) > 5) {
        didDrag = true;
        btn.classList.add("dragging");
        dropdown.classList.remove("visible");
      }
      if (didDrag) {
        data.dragOffset.dx = origDx + moveX;
        data.dragOffset.dy = origDy + moveY;
        updatePosition(video, overlay);
      }
    });

    const endDrag = (e) => {
      if (!isDragging) return;
      isDragging = false;
      btn.classList.remove("dragging");
      try { btn.releasePointerCapture(e.pointerId); } catch (err) {}
      if (didDrag) {
        settings.overlayDragOffset = { dx: data.dragOffset.dx, dy: data.dragOffset.dy };
        try { chrome.storage.local.set({ overlayDragOffset: settings.overlayDragOffset }); } catch (err) {}
      }
    };
    btn.addEventListener("pointerup", endDrag);
    btn.addEventListener("pointercancel", endDrag);

    const dismissEl = btn.querySelector(".dope-dismiss-btn");
    if (dismissEl) {
      dismissEl.addEventListener("click", (e) => {
        e.stopPropagation();
        e.preventDefault();
        dismissedVideos.add(video);
        overlay.style.display = "none";
      });
    }

    btn.addEventListener("click", (e) => {
      e.stopPropagation();
      e.preventDefault();
      if (didDrag) {
        didDrag = false;
        return;
      }
      const isVisible = dropdown.classList.contains("visible");
      closeAllDropdowns();
      if (!isVisible) {
        queryStreamsFromPage();
        queryStreamsFromBackground();
        populateDropdown(dropdown, video);
        dropdown.classList.add("visible");
        const chev = btn.querySelector(".dope-chevron");
        if (chev) chev.classList.add("open");
      }
    });

    document.addEventListener("click", (e) => {
      if (!overlay.contains(e.target)) {
        dropdown.classList.remove("visible");
        const chev = btn.querySelector(".dope-chevron");
        if (chev) chev.classList.remove("open");
      }
    });

    updatePosition(video, overlay);

    if (window.ResizeObserver) {
      const ro = new ResizeObserver(() => updatePosition(video, overlay));
      ro.observe(video);
      data.resizeObserver = ro;
    }
  }

  function closeAllDropdowns() {
    for (const data of trackedVideos.values()) {
      if (data.dropdown) data.dropdown.classList.remove("visible");
      const chev = data.button && data.button.querySelector(".dope-chevron");
      if (chev) chev.classList.remove("open");
    }
  }

  function updateAllPositions() {
    for (const [video, data] of trackedVideos.entries()) {
      updatePosition(video, data.container);
    }
  }

  function updatePosition(video, overlay) {
    if (!video || !overlay || !document.contains(video)) return;
    if (!settings.enableFloatingButton || !shouldTrackVideo(video)) {
      overlay.style.display = "none";
      return;
    }

    const rect = video.getBoundingClientRect();
    if (rect.width < 160 || rect.height < 100 || rect.bottom < 0 || rect.top > window.innerHeight || rect.right <= 0 || rect.left >= window.innerWidth) {
      overlay.style.display = "none";
      return;
    }

    overlay.style.display = "block";
    const scrollX = window.pageXOffset || document.documentElement.scrollLeft;
    const scrollY = window.pageYOffset || document.documentElement.scrollTop;

    let viewportTop = rect.top < 0 && rect.bottom > 80
      ? Math.min(rect.bottom - 44, 12)
      : rect.top + 12;
    let top = viewportTop + scrollY;
    let left = rect.right + scrollX - 160;

    if (settings.buttonPosition === "top-left") {
      left = rect.left + scrollX + 12;
    } else if (settings.buttonPosition === "bottom-right") {
      top = rect.bottom + scrollY - 44;
      left = rect.right + scrollX - 160;
    }

    const tracked = trackedVideos.get(video);
    const dx = (tracked && tracked.dragOffset) ? tracked.dragOffset.dx : 0;
    const dy = (tracked && tracked.dragOffset) ? tracked.dragOffset.dy : 0;

    overlay.style.top = `${Math.max(8, top + dy)}px`;
    overlay.style.left = `${Math.max(8, left + dx)}px`;
  }

  function handleFullscreenChange() {
    const fsEl = document.fullscreenElement || document.webkitFullscreenElement;
    for (const [video, data] of trackedVideos.entries()) {
      if (fsEl && (fsEl === video || fsEl.contains(video))) {
        fsEl.appendChild(data.container);
        data.container.style.position = "absolute";
        data.container.style.top = "18px";
        data.container.style.right = "18px";
        data.container.style.left = "auto";
        data.container.style.zIndex = "2147483647";
      } else {
        document.body.appendChild(data.container);
        data.container.style.position = "absolute";
        data.container.style.zIndex = "2147483647";
        updatePosition(video, data.container);
      }
    }
  }

  function scopeStreamsToVideo(allStreams, video) {
    const host = window.location.hostname.toLowerCase();
    const isMultiFeed =
      ((host.includes("x.com") || host.includes("twitter.com")) && !window.location.pathname.includes("/status/")) ||
      host.includes("facebook.com");
    if (!isMultiFeed || allStreams.length <= 1 || !video) return allStreams;

    // 1. Match by video.poster / twimg media ID
    const poster = video.poster || "";
    const idMatch = poster.match(/\/([0-9]{10,22})\/|media\/([A-Za-z0-9_-]{8,})/);
    const mediaId = idMatch ? (idMatch[1] || idMatch[2]) : "";
    if (mediaId) {
      const byId = allStreams.filter((s) => (s.masterUrl && s.masterUrl.includes(mediaId)) || (s.url && s.url.includes(mediaId)));
      if (byId.length > 0) return byId;
    }

    // 2. Match by video.duration (±3s) across distinct masterUrl groups
    if (Number.isFinite(video.duration) && video.duration > 2) {
      const groups = new Map();
      for (const s of allStreams) {
        const key = s.masterUrl || s.url;
        if (!groups.has(key)) groups.set(key, []);
        groups.get(key).push(s);
      }
      let bestGroup = null;
      let bestDiff = 4.0;
      for (const grp of groups.values()) {
        const dur = grp.find((x) => x.durationSec > 0)?.durationSec || 0;
        if (dur > 0) {
          const diff = Math.abs(dur - video.duration);
          if (diff < bestDiff) {
            bestDiff = diff;
            bestGroup = grp;
          }
        }
      }
      if (bestGroup && bestGroup.length > 0) return bestGroup;
    }

    // 3. On Facebook Reels/Watch, always prefer a single clean full-stream page download rather than 579 KB DASH chunks
    if (host.includes("facebook.com")) {
      const pageUrl = getMediaPageUrl(video);
      return [{
        url: pageUrl,
        masterUrl: "",
        format: "MP4 (Full Muxed)",
        quality: "Best Quality",
        contentLength: 0,
        isMediaStream: true,
        fileName: `${getResolvedTitle(video)}.mp4`
      }];
    }

    // 4. On X.com home feed if exact master couldn't be matched, offer this specific tweet URL via full-stream extractor
    if (host.includes("x.com") || host.includes("twitter.com")) {
      const tweetUrl = getMediaPageUrl(video);
      if (tweetUrl.includes("/status/")) {
        return [{
          url: tweetUrl,
          masterUrl: "",
          format: "MP4 (Full Video)",
          quality: "Best Quality",
          contentLength: 0,
          isMediaStream: true,
          fileName: `${getResolvedTitle(video)}.mp4`
        }];
      }
    }

    return allStreams;
  }

  function populateDropdown(dropdown, video) {
    const resolvedTitle = getResolvedTitle(video);
    let streams = scopeStreamsToVideo([...detectedStreams], video);

    // If HLS stream is present, suppress tiny progressive MSE/preview fragments (< 5MB)
    const hasHls = streams.some((s) => (s.format && s.format.includes("HLS")) || (s.url && s.url.includes(".m3u8")) || s.masterUrl);
    if (hasHls) {
      streams = streams.filter((s) => {
        if ((s.format && s.format.includes("HLS")) || (s.url && s.url.includes(".m3u8")) || s.masterUrl) return true;
        return !s.contentLength || s.contentLength > 5 * 1024 * 1024;
      });
    }

    // Fallback direct <video src="..."> progressive MP4 (e.g. MovieBox CDN) if not yet matched
    const vSrc = video.currentSrc || video.src;
    const stripQuery = (u) => {
      try { const x = new URL(u); return x.origin + x.pathname; } catch (e) { return u; }
    };
    const vSrcBase = vSrc ? stripQuery(vSrc) : "";
    const alreadyHasVSrc = vSrc && streams.some((s) => s.url === vSrc || (vSrcBase && stripQuery(s.url) === vSrcBase));
    if (vSrc && vSrc.startsWith("http") && vSrc !== window.location.href && vSrc !== backgroundTabUrl && !alreadyHasVSrc) {
      const vHeight = video.videoHeight ? `${video.videoHeight}p` : "Auto";
      const qFromUrl = vSrc.match(/(?:^|[^0-9])(2160|1440|1080|720|480|360|240)p(?:[^a-zA-Z0-9]|$)/i);
      const qLabel = qFromUrl ? `${qFromUrl[1]}p` : vHeight;
      const cachedSz = (window.__dopeProbedSizes && window.__dopeProbedSizes[vSrc]) || 0;
      streams.unshift({
        url: vSrc,
        format: vSrc.includes(".webm") ? "WebM" : "MP4",
        quality: qLabel,
        contentLength: cachedSz,
        fileName: `${resolvedTitle}.mp4`
      });
      if (!cachedSz && !(window.__dopeProbedSizes && vSrc in window.__dopeProbedSizes)) {
        window.__dopeProbedSizes = window.__dopeProbedSizes || {};
        window.__dopeProbedSizes[vSrc] = 0;
        chrome.runtime.sendMessage({ action: "probe_media_size", url: vSrc }, (resp) => {
          if (!chrome.runtime.lastError && resp && resp.contentLength > 0) {
            window.__dopeProbedSizes[vSrc] = resp.contentLength;
            updateAllDropdowns();
          }
        });
      }
    }

    // Dailymotion fallback: fetch metadata HLS manifest even before manual player click
    const dmHost = location.hostname.includes("dailymotion.com");
    if (dmHost && !streams.some((s) => s.format && s.format.includes("HLS"))) {
      const dmMatch = (location.pathname + " " + location.search + " " + document.referrer + " " + (backgroundTabUrl || "")).match(/(?:\/video\/|[?&]video=)(x[a-z0-9]{5,10})/i);
      if (dmMatch && dmMatch[1] && !window.__dopeDmFetched?.[dmMatch[1]]) {
        window.__dopeDmFetched = window.__dopeDmFetched || {};
        window.__dopeDmFetched[dmMatch[1]] = true;
        chrome.runtime.sendMessage({ action: "fetch_dailymotion_meta", videoId: dmMatch[1] }, (resp) => {
          if (!chrome.runtime.lastError && resp && resp.media && resp.media.length > 0) {
            if (resp.title) pageVideoTitle = resp.title;
            mergeStreams(resp.media);
            updateAllDropdowns();
          }
        });
      }
    }

    dropdown.innerHTML = "";

    const header = document.createElement("div");
    header.className = "dope-dropdown-header";
    const titleSpan = document.createElement("span");
    titleSpan.className = "dope-dropdown-title";
    titleSpan.textContent = resolvedTitle;
    titleSpan.title = resolvedTitle;
    const countSpan = document.createElement("span");
    countSpan.className = "dope-dropdown-count";
    countSpan.textContent = String(streams.length);
    header.appendChild(titleSpan);
    header.appendChild(countSpan);
    dropdown.appendChild(header);

    if (streams.length === 0) {
      const loadingItem = document.createElement("div");
      loadingItem.className = "dope-dropdown-empty";
      loadingItem.innerHTML = `
        <span>Play video briefly or scan for streams</span>
        <button type="button" class="dope-scan-now-btn">Scan Streams Now</button>
      `;

      const btnScan = loadingItem.querySelector(".dope-scan-now-btn");
      if (btnScan) {
        btnScan.addEventListener("click", (e) => {
          e.stopPropagation();
          btnScan.textContent = "Scanning...";
          queryStreamsFromPage();
          queryStreamsFromBackground();
          setTimeout(() => {
            populateDropdown(dropdown, video);
          }, 500);
        });
      }

      dropdown.appendChild(loadingItem);

      [350, 800, 1500].forEach((delay) => {
        setTimeout(() => {
          if (dropdown.classList.contains("visible") && detectedStreams.length > 0) {
            populateDropdown(dropdown, video);
          }
        }, delay);
      });
    } else {
      streams.slice(0, 12).forEach((stream) => {
        const item = document.createElement("div");
        item.className = "dope-quality-item";

        const isHls = Boolean(stream.masterUrl || (stream.url && stream.url.includes(".m3u8")) || (stream.format && stream.format.includes("HLS")));
        const label = stream.format || (isHls ? "MP4 (HLS)" : "MP4");
        let qualityText = stream.quality || "Best";
        if (qualityText === "Auto") qualityText = "Best Quality";
        let sizeStr = formatBytes(stream.contentLength);
        if (sizeStr !== "--" && stream.isEstimated) sizeStr = `~${sizeStr}`;

        const titleWrap = document.createElement("div");
        titleWrap.className = "dope-quality-title";
        const badgeEl = document.createElement("span");
        badgeEl.className = "dope-quality-badge";
        badgeEl.textContent = label;
        const qualEl = document.createElement("span");
        qualEl.className = "dope-quality-label";
        qualEl.textContent = qualityText;
        titleWrap.appendChild(badgeEl);
        titleWrap.appendChild(qualEl);

        const sizeEl = document.createElement("span");
        sizeEl.className = "dope-quality-size";
        sizeEl.textContent = sizeStr;

        item.appendChild(titleWrap);
        item.appendChild(sizeEl);

        item.addEventListener("click", (e) => {
          e.stopPropagation();
          dropdown.classList.remove("visible");
          const chev = dropdown.parentElement && dropdown.parentElement.querySelector(".dope-chevron");
          if (chev) chev.classList.remove("open");
          doSendDownload(stream, video);
        });

        dropdown.appendChild(item);
      });
    }

    const action = document.createElement("div");
    action.className = "dope-dropdown-action";
    action.textContent = "Open in DOPE Media Inspector";
    action.addEventListener("click", (e) => {
      e.stopPropagation();
      dropdown.classList.remove("visible");

      const validStreams = streams.map((s) => ({
        ...s,
        url: s.url || backgroundTabUrl || window.location.href,
        masterUrl: s.masterUrl || "",
        audioUrl: s.audioUrl || "",
        referer: s.referer || window.location.href
      }));

      chrome.runtime.sendMessage({
        action: "open_selection_dialog",
        title: resolvedTitle,
        tabUrl: backgroundTabUrl || window.location.href,
        streams: validStreams
      });
    });
    dropdown.appendChild(action);
  }

  function updateAllDropdowns() {
    for (const [video, data] of trackedVideos.entries()) {
      if (data.dropdown && data.dropdown.classList.contains("visible")) {
        populateDropdown(data.dropdown, video);
      }
    }
  }

  function getMediaPageUrl(video) {
    const topOrLocalUrl = (window !== window.top && backgroundTabUrl) ? backgroundTabUrl : window.location.href;
    const host = (new URL(topOrLocalUrl).hostname || window.location.hostname).toLowerCase();

    if (host.includes("facebook.com")) {
      if (video) {
        const link = video.closest("div[role='article'], div[role='main'], div[data-pagelet]")?.querySelector("a[href*='/reel/'], a[href*='/watch/'], a[href*='/videos/'], a[href*='permalink'], a[href*='/posts/']")
                  || video.closest("a[href*='/reel/'], a[href*='/watch/'], a[href*='/videos/']");
        if (link && link.href) return link.href;
      }
      return topOrLocalUrl;
    }

    if (host.includes("twitter.com") || host.includes("x.com")) {
      if (video) {
        const tweet = video.closest("article[data-testid='tweet']");
        const link = tweet?.querySelector("a[href*='/status/']");
        if (link && link.href) return link.href;
      }
      return topOrLocalUrl;
    }

    if (host.includes("instagram.com")) {
      if (video) {
        const link = video.closest("article")?.querySelector("a[href*='/reel/'], a[href*='/p/']")
                  || video.closest("a[href*='/reel/'], a[href*='/p/']");
        if (link && link.href) return link.href;
      }
      return topOrLocalUrl;
    }

    if (host.includes("tiktok.com")) {
      if (video) {
        const link = video.closest("div[data-e2e='feed-item']")?.querySelector("a[href*='/video/']")
                  || video.closest("a[href*='/video/']");
        if (link && link.href) return link.href;
      }
      return topOrLocalUrl;
    }

    if (host.includes("reddit.com")) {
      if (video) {
        const post = video.closest("shreddit-post, div[data-testid='post-container']");
        const link = post?.querySelector("a[data-testid='post-title'], a[href*='/comments/']");
        if (link && link.href) return link.href;
      }
      return topOrLocalUrl;
    }

    return topOrLocalUrl;
  }

  function doSendDownload(stream, video) {
    if (!stream) return;

    const specificPageUrl = getMediaPageUrl(video);
    const pageHost = (new URL(specificPageUrl).hostname || window.location.hostname).toLowerCase();
    const isHlsOrDash = Boolean(
      stream.masterUrl ||
      (stream.url && (stream.url.includes(".m3u8") || stream.url.includes(".mpd"))) ||
      (stream.format && (stream.format.includes("HLS") || stream.format.includes("DASH")))
    );

    const isDedicatedPortal = pageHost.includes("youtube.com") || pageHost.includes("youtu.be") ||
                              pageHost.includes("dailymotion.com") ||
                              pageHost.includes("facebook.com") || pageHost.includes("fb.watch") ||
                              pageHost.includes("instagram.com") ||
                              pageHost.includes("twitter.com") || pageHost.includes("x.com") ||
                              pageHost.includes("tiktok.com") ||
                              pageHost.includes("reddit.com") ||
                              pageHost.includes("ok.ru");

    const isExtractorPortal =
      isDedicatedPortal &&
      (pageHost.includes("youtube.com") ||
        pageHost.includes("youtu.be") ||
        pageHost.includes("dailymotion.com") ||
        pageHost.includes("facebook.com") ||
        pageHost.includes("fb.watch") ||
        ((pageHost.includes("x.com") || pageHost.includes("twitter.com")) && !stream.masterUrl && specificPageUrl.includes("/status/")));
    const downloadUrl = (isExtractorPortal && (!stream.masterUrl || pageHost.includes("dailymotion.com") || pageHost.includes("facebook.com") || pageHost.includes("fb.watch")))
      ? specificPageUrl
      : (stream.masterUrl || stream.url || specificPageUrl);

    const cleanTitle = getResolvedTitle(video);
    let ext = "mp4";
    if (stream.format && stream.format.toLowerCase().includes("webm")) ext = "webm";
    else if (stream.format && stream.format.toLowerCase().includes("m4a")) ext = "m4a";

    let fileName = stream.fileName || "";
    const lowFn = fileName.toLowerCase().trim();
    const stemFn = lowFn.replace(/\.[a-z0-9]{1,5}$/, "");
    const isGeneric =
      !fileName ||
      /^[a-z0-9]{1,2}$/i.test(stemFn) ||
      /^(dailymotion|dailymotion video player|youtube|vubix|cinetaro|moviebox|officialmoviebox|moviesmela|hindilinks4u|new message!?|hq|lq|hd|sd)$/i.test(stemFn) ||
      lowFn === "video.mp4" ||
      lowFn === "download.bin" ||
      lowFn.includes("cat player") ||
      lowFn.includes("3rd player") ||
      lowFn.includes("vidstreaming") ||
      lowFn.startsWith("player") ||
      lowFn.startsWith("server") ||
      lowFn.startsWith("media_") ||
      lowFn.includes("videoplayback") ||
      lowFn.endsWith(".m3u8") ||
      lowFn.endsWith(".mpd") ||
      lowFn.endsWith(".bin") ||
      lowFn.startsWith("playlist") ||
      lowFn.startsWith("index") ||
      lowFn.startsWith("master");

    if (isGeneric) {
      const qTag = stream.quality && stream.quality !== "Auto" ? `_${stream.quality.replace(/[^a-zA-Z0-9]/g, "")}` : "";
      fileName = `${cleanTitle}${qTag}.${ext}`;
    }

    showDownloadToast(`Queued "${cleanTitle}" in DOPE`);

    chrome.runtime.sendMessage({
      action: "trigger_download",
      url: downloadUrl,
      masterUrl: stream.masterUrl || "",
      audioUrl: stream.audioUrl || "",
      rawStreamUrl: stream.url || "",
      referer: stream.referer || window.location.href,
      pageUrl: specificPageUrl,
      title: cleanTitle,
      fileName: fileName,
      format: stream.format || "MP4",
      quality: stream.quality || "",
      contentLength: stream.contentLength || 0,
      itag: stream.itag || 0,
      isYouTube: pageHost.includes("youtube.com") || pageHost.includes("youtu.be"),
      isMediaStream: isHlsOrDash || isDedicatedPortal
    });
  }

  let toastTimerId = null;
  function showDownloadToast(text) {
    let toast = document.getElementById("dope-download-toast");
    if (!toast) {
      toast = document.createElement("div");
      toast.id = "dope-download-toast";
      toast.className = "dope-download-toast";
      document.body.appendChild(toast);
    }

    // Extract clean filename if wrapped in Queued "..." in DOPE
    let headline = "Sent to DOPE";
    let detail = text || "Download queued";
    const m = /^Queued\s+"(.+)"\s+in\s+DOPE$/i.exec(detail);
    if (m) {
      headline = "Sent to DOPE Download Manager";
      detail = m[1];
    }

    const iconUrl = (typeof chrome !== "undefined" && chrome.runtime && chrome.runtime.getURL)
      ? chrome.runtime.getURL("icons/icon32.png")
      : "";

    toast.textContent = "";
    const inner = document.createElement("div");
    inner.className = "dope-toast-inner";

    const iconWrap = document.createElement("div");
    iconWrap.className = "dope-toast-icon";
    if (iconUrl) {
      const img = document.createElement("img");
      img.src = iconUrl;
      img.alt = "";
      iconWrap.appendChild(img);
    } else {
      iconWrap.innerHTML = LOGO_SVG;
    }

    const textWrap = document.createElement("div");
    textWrap.className = "dope-toast-text";
    const eyebrow = document.createElement("div");
    eyebrow.className = "dope-toast-eyebrow";
    eyebrow.textContent = headline;
    const titleEl = document.createElement("div");
    titleEl.className = "dope-toast-title";
    titleEl.textContent = detail;
    textWrap.appendChild(eyebrow);
    textWrap.appendChild(titleEl);

    inner.appendChild(iconWrap);
    inner.appendChild(textWrap);

    const bar = document.createElement("div");
    bar.className = "dope-toast-bar";
    const barFill = document.createElement("div");
    barFill.className = "dope-toast-bar-fill";
    bar.appendChild(barFill);

    toast.appendChild(inner);
    toast.appendChild(bar);

    toast.classList.remove("show");
    void toast.offsetWidth;
    toast.classList.add("show");

    if (toastTimerId) clearTimeout(toastTimerId);
    toastTimerId = setTimeout(() => {
      toast.classList.remove("show");
    }, 3200);
  }

  function formatBytes(bytes) {
    if (!bytes || bytes <= 0) return "--";
    const k = 1024;
    const sizes = ["B", "KB", "MB", "GB", "TB"];
    const i = Math.floor(Math.log(bytes) / Math.log(k));
    return parseFloat((bytes / Math.pow(k, i)).toFixed(1)) + " " + sizes[i];
  }
})();
