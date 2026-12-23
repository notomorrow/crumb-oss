(() => {
	"use strict";

	const state = {
		authRequired: true,
		authenticated: false,
		user: "",
		streams: [],
		activeStream: "",
		latestChange: 0,
		version: "",
		wrapLines: false,
		renderToken: 0,
	};

	const IMAGE_EXTENSIONS = new Set([".png", ".jpg", ".jpeg", ".gif", ".webp", ".bmp", ".ico", ".svg"]);
	const INLINE_TEXT_LIMIT = 1024 * 1024;

	const el = {
		loginView: document.getElementById("login-view"),
		loginForm: document.getElementById("login-form"),
		loginToken: document.getElementById("login-token"),
		loginError: document.getElementById("login-error"),
		loginSubmit: document.getElementById("login-submit"),
		appShell: document.getElementById("app-shell"),
		streamSelect: document.getElementById("stream-select"),
		userBadge: document.getElementById("user-badge"),
		logoutBtn: document.getElementById("logout-btn"),
		themeToggle: document.getElementById("theme-toggle"),
		main: document.getElementById("main"),
		footerInfo: document.getElementById("footer-info"),
		tabs: Array.from(document.querySelectorAll(".tab")),
	};

	function escapeHtml(text) {
		return String(text ?? "")
			.replace(/&/g, "&amp;")
			.replace(/</g, "&lt;")
			.replace(/>/g, "&gt;")
			.replace(/"/g, "&quot;")
			.replace(/'/g, "&#39;");
	}

	function formatBytes(bytes) {
		const n = Number(bytes || 0);
		if (n < 1024) return `${n} B`;
		if (n < 1024 * 1024) return `${(n / 1024).toFixed(n < 10 * 1024 ? 1 : 0)} KiB`;
		if (n < 1024 * 1024 * 1024) return `${(n / (1024 * 1024)).toFixed(1)} MiB`;
		return `${(n / (1024 * 1024 * 1024)).toFixed(2)} GiB`;
	}

	function formatRelativeTime(unixSeconds) {
		const ts = Number(unixSeconds || 0) * 1000;
		if (!ts) return "";
		const diff = Math.round((Date.now() - ts) / 1000);
		const abs = Math.abs(diff);
		const suffix = diff >= 0 ? "ago" : "from now";
		if (abs < 45) return "just now";
		if (abs < 3600) return `${Math.round(abs / 60)}m ${suffix}`;
		if (abs < 86400) return `${Math.round(abs / 3600)}h ${suffix}`;
		if (abs < 86400 * 30) return `${Math.round(abs / 86400)}d ${suffix}`;
		return new Date(ts).toLocaleDateString();
	}

	function formatAbsoluteTime(unixSeconds) {
		const ts = Number(unixSeconds || 0) * 1000;
		if (!ts) return "";
		return new Date(ts).toLocaleString();
	}

	function firstLine(text) {
		const trimmed = String(text || "").trim();
		if (!trimmed) return "(no description)";
		const nl = trimmed.indexOf("\n");
		return nl === -1 ? trimmed : trimmed.slice(0, nl);
	}

	function isImagePath(path) {
		const lower = String(path || "").toLowerCase();
		const dot = lower.lastIndexOf(".");
		return dot !== -1 && IMAGE_EXTENSIONS.has(lower.slice(dot));
	}

	function encodeParams(obj) {
		const params = new URLSearchParams();
		for (const [k, v] of Object.entries(obj)) {
			if (v !== undefined && v !== null && v !== "") {
				params.set(k, String(v));
			}
		}
		return params.toString();
	}

	function contentUrl(stream, path, change, download = false) {
		const qs = encodeParams({
			stream,
			path,
			change: change || undefined,
			download: download ? "1" : undefined,
		});
		return `api/file/content?${qs}`;
	}

	function fileRoute(stream, path, change, tab) {
		return `#/file?${encodeParams({ stream, path, change, tab })}`;
	}

	function filesRoute(stream, dir, change) {
		return `#/files?${encodeParams({ stream, dir, change })}`;
	}

	async function apiFetch(path, options = {}) {
		const response = await fetch(path, {
			credentials: "same-origin",
			...options,
		});
		if (response.status === 401 && !path.startsWith("api/session")) {
			state.authenticated = false;
			state.user = "";
			showLogin();
			throw new Error("Authentication required");
		}
		if (!response.ok) {
			let msg = `${response.status} ${response.statusText}`;
			try {
				const data = await response.json();
				if (data && data.error) msg = data.error;
			} catch (_) {
				// Ignore JSON parse errors on error responses.
			}
			throw new Error(msg);
		}
		return response.json();
	}

	async function apiText(path) {
		const response = await fetch(path, { credentials: "same-origin" });
		if (response.status === 401) {
			state.authenticated = false;
			state.user = "";
			showLogin();
			throw new Error("Authentication required");
		}
		if (!response.ok) {
			throw new Error(`${response.status} ${response.statusText}`);
		}
		return response.text();
	}

	function parseRoute() {
		const raw = window.location.hash.replace(/^#/, "") || "/changes";
		const qIndex = raw.indexOf("?");
		const path = qIndex === -1 ? raw : raw.slice(0, qIndex);
		const params = new URLSearchParams(qIndex === -1 ? "" : raw.slice(qIndex + 1));
		return { path, params };
	}

	function setActiveTab(name) {
		for (const tab of el.tabs) {
			tab.classList.toggle("active", tab.dataset.tab === name);
		}
	}

	function applyTheme(theme) {
		if (theme === "light" || theme === "dark") {
			document.documentElement.setAttribute("data-theme", theme);
		} else {
			document.documentElement.removeAttribute("data-theme");
		}
	}

	function initTheme() {
		const saved = localStorage.getItem("crumb.theme");
		if (saved === "light" || saved === "dark") {
			applyTheme(saved);
		}
		el.themeToggle.addEventListener("click", () => {
			const current = document.documentElement.getAttribute("data-theme");
			const prefersDark = window.matchMedia && window.matchMedia("(prefers-color-scheme: dark)").matches;
			let next;
			if (!current) {
				next = prefersDark ? "light" : "dark";
			} else if (current === "dark") {
				next = "light";
			} else {
				next = "dark";
			}
			applyTheme(next);
			localStorage.setItem("crumb.theme", next);
		});
	}

	function showLogin() {
		el.appShell.hidden = true;
		el.loginView.hidden = false;
		el.loginError.hidden = true;
		el.loginToken.focus();
	}

	function showApp() {
		el.loginView.hidden = true;
		el.appShell.hidden = false;
		if (state.authRequired) {
			el.logoutBtn.hidden = false;
			if (state.user) {
				el.userBadge.textContent = state.user;
				el.userBadge.hidden = false;
			} else {
				el.userBadge.hidden = true;
			}
		} else {
			el.logoutBtn.hidden = true;
			el.userBadge.hidden = true;
		}
	}

	async function loadBootstrap() {
		const [info, depotData] = await Promise.all([
			apiFetch("api/info"),
			apiFetch("api/depots"),
		]);
		state.latestChange = info.latestChange || 0;
		state.version = info.version || "";
		if (info.user) {
			state.user = info.user;
			el.userBadge.textContent = state.user;
			el.userBadge.hidden = false;
		}
		state.streams = [];
		for (const depot of depotData.depots || []) {
			for (const stream of depot.streams || []) {
				state.streams.push({
					depot: depot.name,
					name: stream.name,
					root: stream.root,
					state: stream.state,
				});
			}
		}

		const savedStream = localStorage.getItem("crumb.stream");
		const hasSaved = state.streams.some((s) => s.root === savedStream);
		state.activeStream = hasSaved ? savedStream : (state.streams[0]?.root || "");

		el.streamSelect.innerHTML = state.streams
			.map((s) => {
				const selected = s.root === state.activeStream ? " selected" : "";
				const closed = s.state === "Closed" ? " (closed)" : "";
				return `<option value="${escapeHtml(s.root)}"${selected}>${escapeHtml(s.root)}${closed}</option>`;
			})
			.join("");

		el.footerInfo.textContent = [
			state.version || "crumb",
			state.latestChange ? `head @${state.latestChange}` : "empty server",
			"read-only",
		].join(" / ");
	}

	function parseUnifiedDiff(diffText) {
		const lines = String(diffText || "").split(/\r?\n/);
		if (lines.length && lines[lines.length - 1] === "") {
			lines.pop();
		}
		const rows = [];
		let oldLine = 0;
		let newLine = 0;
		let added = 0;
		let removed = 0;

		for (const line of lines) {
			if (line.startsWith("--- ") || line.startsWith("+++ ")) {
				continue;
			}
			if (line.startsWith("@@")) {
				const m = /^@@ -(\d+)(?:,\d+)? \+(\d+)(?:,\d+)? @@/.exec(line);
				if (m) {
					oldLine = Number(m[1]);
					newLine = Number(m[2]);
				}
				rows.push({ kind: "hunk", text: line });
			} else if (line.startsWith("+")) {
				added++;
				rows.push({ kind: "add", oldLn: "", newLn: newLine++, sig: "+", text: line.slice(1) });
			} else if (line.startsWith("-")) {
				removed++;
				rows.push({ kind: "del", oldLn: oldLine++, newLn: "", sig: "-", text: line.slice(1) });
			} else if (line.startsWith("\\")) {
				rows.push({ kind: "meta", text: line });
			} else {
				rows.push({ kind: "ctx", oldLn: oldLine++, newLn: newLine++, sig: " ", text: line.startsWith(" ") ? line.slice(1) : line });
			}
		}
		return { rows, added, removed };
	}

	function renderDiffContent(fileDiff) {
		if (fileDiff.error) {
			return `<div class="state-box"><div class="alert alert-error">${escapeHtml(fileDiff.error)}</div></div>`;
		}
		if (fileDiff.binary) {
			const parts = [];
			if (fileDiff.fromChange) {
				parts.push(`${formatBytes(fileDiff.fromSize)} (@${fileDiff.fromChange})`);
			} else {
				parts.push("(none)");
			}
			parts.push("→");
			if (fileDiff.action === "Delete" || fileDiff.action === "MoveDelete") {
				parts.push("(deleted)");
			} else {
				parts.push(`${formatBytes(fileDiff.toSize)} (@${fileDiff.toChange})`);
			}
			return `<div class="state-box">Binary file (${escapeHtml(fileDiff.type)}) · ${parts.join(" ")}</div>`;
		}
		if (fileDiff.tooLarge) {
			return `<div class="state-box">File is too large for inline diff (${formatBytes(fileDiff.toSize)}). Open the file to download it.</div>`;
		}
		if (!fileDiff.diff) {
			return `<div class="state-box">No line differences.</div>`;
		}

		const parsed = parseUnifiedDiff(fileDiff.diff);
		const html = parsed.rows
			.map((row) => {
				if (row.kind === "hunk") {
					return `<tr class="line-hunk"><td colspan="4">${escapeHtml(row.text)}</td></tr>`;
				}
				if (row.kind === "meta") {
					return `<tr class="line-meta"><td colspan="4">${escapeHtml(row.text)}</td></tr>`;
				}
				const cls = row.kind === "add" ? "line-add" : row.kind === "del" ? "line-del" : "";
				return `<tr class="${cls}"><td class="ln">${row.oldLn}</td><td class="ln">${row.newLn}</td><td class="sig">${row.sig}</td><td class="code">${escapeHtml(row.text)}</td></tr>`;
			})
			.join("");
		return `<div class="diff-scroll"><table class="diff-table"><tbody>${html}</tbody></table></div>`;
	}

	function renderError(message) {
		el.main.innerHTML = `<div class="alert alert-error">${escapeHtml(message)}</div>`;
	}

	function renderLoading() {
		el.main.innerHTML = `<div class="state-box">Loading…</div>`;
	}

	async function renderChangesView(params, token) {
		setActiveTab("changes");
		const stream = params.get("stream") || state.activeStream;
		if (!stream) {
			el.main.innerHTML = `<div class="card state-box">No depots or streams found on this server yet.</div>`;
			return;
		}
		if (stream !== state.activeStream && state.streams.some((s) => s.root === stream)) {
			state.activeStream = stream;
			el.streamSelect.value = stream;
		}
		const pathFilter = params.get("path") || "";

		el.main.innerHTML = `
			<form id="changes-filter" class="toolbar">
				<div class="grow">
					<input type="search" id="changes-path" placeholder="Filter by path pattern (e.g. Source/...)" value="${escapeHtml(pathFilter)}">
				</div>
				<button type="submit" class="btn">Filter</button>
			</form>
			<div class="card">
				<ul id="changes-list" class="list"><li class="state-box">Loading changes…</li></ul>
			</div>
			<div id="changes-more" class="load-more"></div>
		`;

		const form = document.getElementById("changes-filter");
		const input = document.getElementById("changes-path");
		const list = document.getElementById("changes-list");
		const more = document.getElementById("changes-more");

		form.addEventListener("submit", (e) => {
			e.preventDefault();
			const q = input.value.trim();
			window.location.hash = `#/changes?${encodeParams({ stream, path: q })}`;
		});

		let nextBefore = null;
		let loadedCount = 0;

		async function loadPage(append) {
			const qs = encodeParams({ stream, path: pathFilter, before: append ? nextBefore : undefined, max: 40 });
			const data = await apiFetch(`api/changes?${qs}`);
			if (token !== state.renderToken) return;

			const items = data.changes || [];
			if (!append && items.length === 0) {
				list.innerHTML = `<li class="state-box">No submitted changes yet${pathFilter ? " matching that filter" : ""}.</li>`;
				more.innerHTML = "";
				return;
			}

			const html = items
				.map((c) => {
					const title = firstLine(c.description);
					const rel = formatRelativeTime(c.time);
					const abs = formatAbsoluteTime(c.time);
					const fileLabel = `${c.numFiles} file${c.numFiles === 1 ? "" : "s"}`;
					return `
						<li class="list-item">
							<a class="row-link" href="#/change/${c.id}">
								<span class="change-pill">@${c.id}</span>
								<div class="row-main">
									<div class="row-title">${escapeHtml(title)}</div>
									<div class="row-meta">
										<span>${escapeHtml(c.user)}${c.workspace ? ` · ${escapeHtml(c.workspace)}` : ""}</span>
										<span title="${escapeHtml(abs)}">${escapeHtml(rel)}</span>
									</div>
								</div>
								<span class="count-pill">${fileLabel}</span>
							</a>
						</li>`;
				})
				.join("");

			if (append) {
				list.insertAdjacentHTML("beforeend", html);
			} else {
				list.innerHTML = html;
			}
			loadedCount += items.length;
			nextBefore = data.hasMore ? data.nextBefore : null;

			if (data.hasMore && nextBefore) {
				more.innerHTML = `<button type="button" class="btn" id="load-more-btn">Load older changes</button>`;
				document.getElementById("load-more-btn").addEventListener("click", async (e) => {
					e.target.disabled = true;
					e.target.textContent = "Loading…";
					try {
						await loadPage(true);
					} catch (err) {
						e.target.disabled = false;
						e.target.textContent = "Load older changes";
					}
				});
			} else {
				more.innerHTML = "";
			}
		}

		await loadPage(false);
	}

	async function renderChangeDetail(changeId, token) {
		setActiveTab("changes");
		renderLoading();
		const data = await apiFetch(`api/changes/${encodeURIComponent(changeId)}`);
		if (token !== state.renderToken) return;

		const files = data.files || [];
		const fileCards = files
			.map((f, idx) => {
				const canView = f.action !== "Delete" && f.action !== "MoveDelete";
				const viewLink = canView ? `<a class="btn btn-sm" href="${escapeHtml(fileRoute(data.stream, f.path, data.id))}">View</a>` : "";
				return `
					<section class="diff-card" data-idx="${idx}" data-path="${escapeHtml(f.path)}">
						<div class="diff-header collapsed">
							<span class="badge badge-${escapeHtml(f.action)}">${escapeHtml(f.action)}</span>
							<span class="diff-path">${escapeHtml(f.path)}</span>
							<span class="stat-summary" data-stat></span>
							<div class="diff-actions">
								<span class="muted mono" style="font-size:11.5px">${f.isText ? "" : formatBytes(f.size)}</span>
								${viewLink}
								<button type="button" class="btn btn-sm" data-toggle-diff>Show diff</button>
							</div>
						</div>
						<div data-diff-body hidden></div>
					</section>
				`;
			})
			.join("");

		el.main.innerHTML = `
			<div class="detail-head">
				<div class="detail-top">
					<a class="btn btn-sm" href="#/changes?${encodeParams({ stream: data.stream })}">← Changes</a>
					<span class="change-pill">@${data.id}</span>
					<span class="badge badge-muted mono">${escapeHtml(data.stream)}</span>
					${files.length > 0 ? `<button type="button" class="btn btn-sm" id="load-all-diffs" style="margin-left:auto">Load all diffs</button>` : ""}
				</div>
				<p class="detail-desc">${escapeHtml(data.description || "(no description)")}</p>
				<div class="meta-strip">
					<span><strong>${escapeHtml(data.user)}</strong>${data.workspace ? ` @ ${escapeHtml(data.workspace)}` : ""}</span>
					<span title="${escapeHtml(formatAbsoluteTime(data.time))}">${escapeHtml(formatRelativeTime(data.time))} · ${escapeHtml(formatAbsoluteTime(data.time))}</span>
					<span>${files.length} file${files.length === 1 ? "" : "s"}</span>
				</div>
			</div>
			<div id="diff-list">${fileCards || `<div class="card state-box">No files in this change.</div>`}</div>
		`;

		function applyDiffToCard(card, diffObj) {
			const header = card.querySelector(".diff-header");
			const body = card.querySelector("[data-diff-body]");
			const btn = card.querySelector("[data-toggle-diff]");
			const stat = card.querySelector("[data-stat]");

			body.innerHTML = renderDiffContent(diffObj);
			if (!diffObj.binary && !diffObj.tooLarge && !diffObj.error && diffObj.diff) {
				const parsed = parseUnifiedDiff(diffObj.diff);
				stat.innerHTML = `<span class="stat-add">+${parsed.added}</span><span class="stat-del">−${parsed.removed}</span>`;
			}
			body.hidden = false;
			header.classList.remove("collapsed");
			btn.textContent = "Hide diff";
			card.dataset.loaded = "1";
		}

		for (const card of el.main.querySelectorAll(".diff-card")) {
			const btn = card.querySelector("[data-toggle-diff]");
			const header = card.querySelector(".diff-header");
			const body = card.querySelector("[data-diff-body]");
			const filePath = card.dataset.path;

			btn.addEventListener("click", async () => {
				if (card.dataset.loaded === "1") {
					const willHide = !body.hidden;
					body.hidden = willHide;
					header.classList.toggle("collapsed", willHide);
					btn.textContent = willHide ? "Show diff" : "Hide diff";
					return;
				}
				btn.disabled = true;
				btn.textContent = "Loading…";
				try {
					const res = await apiFetch(`api/changes/${encodeURIComponent(data.id)}/diff?${encodeParams({ path: filePath })}`);
					if (token !== state.renderToken) return;
					if (res.files && res.files[0]) {
						applyDiffToCard(card, res.files[0]);
					}
				} catch (err) {
					body.innerHTML = `<div class="state-box"><div class="alert alert-error">${escapeHtml(err.message)}</div></div>`;
					body.hidden = false;
					header.classList.remove("collapsed");
					btn.textContent = "Retry";
				} finally {
					btn.disabled = false;
				}
			});
		}

		const loadAllBtn = document.getElementById("load-all-diffs");
		if (loadAllBtn) {
			loadAllBtn.addEventListener("click", async () => {
				loadAllBtn.disabled = true;
				loadAllBtn.textContent = "Loading…";
				try {
					const res = await apiFetch(`api/changes/${encodeURIComponent(data.id)}/diff`);
					if (token !== state.renderToken) return;
					const byPath = new Map((res.files || []).map((f) => [f.path.toLowerCase(), f]));
					for (const card of el.main.querySelectorAll(".diff-card")) {
						const match = byPath.get(card.dataset.path.toLowerCase());
						if (match) applyDiffToCard(card, match);
					}
					loadAllBtn.textContent = res.truncated ? "Loaded (truncated)" : "Diffs loaded";
				} catch (err) {
					loadAllBtn.disabled = false;
					loadAllBtn.textContent = "Load all diffs";
				}
			});

			// Automatically expand diffs for compact changes so mobile browsing is immediate.
			if (files.length > 0 && files.length <= 5) {
				loadAllBtn.click();
			}
		}
	}

	function renderBreadcrumbs(stream, dir, change, isFile = false) {
		const parts = dir ? dir.split("/").filter(Boolean) : [];
		const crumbs = [`<a href="${escapeHtml(filesRoute(stream, "", change))}">${escapeHtml(stream)}</a>`];
		let acc = "";
		parts.forEach((part, idx) => {
			acc = acc ? `${acc}/${part}` : part;
			const isLast = idx === parts.length - 1;
			crumbs.push(`<span class="sep">/</span>`);
			if (isLast && !isFile) {
				crumbs.push(`<span>${escapeHtml(part)}</span>`);
			} else if (isLast && isFile) {
				crumbs.push(`<span>${escapeHtml(part)}</span>`);
			} else {
				crumbs.push(`<a href="${escapeHtml(filesRoute(stream, acc, change))}">${escapeHtml(part)}</a>`);
			}
		});
		return `<nav class="breadcrumbs" aria-label="Breadcrumb">${crumbs.join("")}</nav>`;
	}

	async function renderFilesView(params, token) {
		setActiveTab("files");
		const stream = params.get("stream") || state.activeStream;
		if (!stream) {
			el.main.innerHTML = `<div class="card state-box">No streams available.</div>`;
			return;
		}
		if (stream !== state.activeStream && state.streams.some((s) => s.root === stream)) {
			state.activeStream = stream;
			el.streamSelect.value = stream;
		}
		const dir = params.get("dir") || "";
		const change = params.get("change") || "";
		const q = params.get("q") || "";

		renderLoading();
		const data = await apiFetch(`api/files?${encodeParams({ stream, dir, change, q })}`);
		if (token !== state.renderToken) return;

		const folders = data.folders || [];
		const files = data.files || [];

		const rows = [];
		if (dir && !q) {
			const parent = dir.includes("/") ? dir.slice(0, dir.lastIndexOf("/")) : "";
			rows.push(`
				<li class="list-item">
					<a class="file-row" href="${escapeHtml(filesRoute(data.stream, parent, change))}">
						<span class="file-icon">↩</span>
						<span class="file-name">..</span>
						<span class="file-meta"></span>
					</a>
				</li>
			`);
		}

		for (const folder of folders) {
			rows.push(`
				<li class="list-item">
					<a class="file-row" href="${escapeHtml(filesRoute(data.stream, folder.path, change))}">
						<span class="file-icon">📁</span>
						<span class="file-name">${escapeHtml(folder.name)}/</span>
						<span class="file-meta">
							<span>${folder.fileCount}</span>
							<span class="mono muted">@${folder.latestChange}</span>
						</span>
					</a>
				</li>
			`);
		}

		for (const file of files) {
			const display = q ? file.path : file.path.slice(dir ? dir.length + 1 : 0);
			const lockBadge = file.isExclusive ? `<span class="badge badge-lock" title="Exclusive lock type">EX</span>` : "";
			rows.push(`
				<li class="list-item">
					<a class="file-row" href="${escapeHtml(fileRoute(data.stream, file.path, change))}">
						<span class="file-icon">${file.isText ? "📄" : isImagePath(file.path) ? "🖼" : "📦"}</span>
						<span class="file-name">${escapeHtml(display)}</span>
						<span class="file-meta">
							${lockBadge}
							<span>${formatBytes(file.size)}</span>
							<span class="mono muted">@${file.change}</span>
						</span>
					</a>
				</li>
			`);
		}

		el.main.innerHTML = `
			${renderBreadcrumbs(data.stream, data.dir, change, false)}
			<form id="files-filter" class="toolbar">
				<div class="grow">
					<input type="search" id="files-q" placeholder="Find files in ${escapeHtml(data.dir || "stream")}…" value="${escapeHtml(q)}">
				</div>
				<input type="number" id="files-change" min="1" placeholder="@head" value="${escapeHtml(change)}" style="width:100px" title="Pin to change number">
				<button type="submit" class="btn">Go</button>
			</form>
			<div class="card">
				<ul class="list">${rows.join("") || `<li class="state-box">No files found.</li>`}</ul>
			</div>
			<div class="footer" style="padding-bottom:0">Showing snapshot at <span class="mono">@${data.change}</span></div>
		`;

		document.getElementById("files-filter").addEventListener("submit", (e) => {
			e.preventDefault();
			const nextQ = document.getElementById("files-q").value.trim();
			const nextChange = document.getElementById("files-change").value.trim();
			window.location.hash = `#/files?${encodeParams({ stream: data.stream, dir: data.dir, change: nextChange, q: nextQ })}`;
		});
	}

	async function renderFileView(params, token) {
		setActiveTab("files");
		const stream = params.get("stream") || state.activeStream;
		const path = params.get("path") || "";
		const change = params.get("change") || "";
		const tab = params.get("tab") || "content";

		if (!stream || !path) {
			renderError("Missing stream or file path.");
			return;
		}

		renderLoading();
		const logData = await apiFetch(`api/file/log?${encodeParams({ stream, path, change, max: 50 })}`);
		if (token !== state.renderToken) return;

		const revisions = logData.revisions || [];
		const currentRev = revisions[0];
		if (!currentRev) {
			renderError("File revision not found.");
			return;
		}

		const isRemoved = currentRev.action === "Delete" || currentRev.action === "MoveDelete";
		const dlUrl = contentUrl(stream, path, currentRev.change, true);
		const inlineUrl = contentUrl(stream, path, currentRev.change, false);

		el.main.innerHTML = `
			${renderBreadcrumbs(stream, path, change, true)}
			<div class="detail-head">
				<div class="detail-top">
					<span class="change-pill">@${currentRev.change}</span>
					<span class="badge badge-${escapeHtml(currentRev.action)}">${escapeHtml(currentRev.action)}</span>
					<span class="badge badge-muted mono">${escapeHtml(currentRev.type)}</span>
					<span class="muted" style="font-size:12.5px">${formatBytes(currentRev.size)}</span>
					<div style="margin-left:auto; display:flex; gap:6px; flex-wrap:wrap">
						${tab === "content" && currentRev.isText && !isRemoved ? `<button type="button" class="btn btn-sm" id="wrap-toggle">${state.wrapLines ? "No wrap" : "Wrap"}</button>` : ""}
						${!isRemoved ? `<a class="btn btn-sm" href="${escapeHtml(dlUrl)}" download>Download</a>` : ""}
					</div>
				</div>
				<div class="meta-strip">
					<span><strong>${escapeHtml(currentRev.user)}</strong>${currentRev.workspace ? ` @ ${escapeHtml(currentRev.workspace)}` : ""}</span>
					<span title="${escapeHtml(formatAbsoluteTime(currentRev.time))}">${escapeHtml(formatRelativeTime(currentRev.time))}</span>
					<span>${escapeHtml(firstLine(currentRev.description))}</span>
				</div>
			</div>

			<div class="subtabs">
				<a class="subtab ${tab === "content" ? "active" : ""}" href="${escapeHtml(fileRoute(stream, path, change, "content"))}">Content</a>
				<a class="subtab ${tab === "diff" ? "active" : ""}" href="${escapeHtml(fileRoute(stream, path, change, "diff"))}">Diff vs prev</a>
				<a class="subtab ${tab === "history" ? "active" : ""}" href="${escapeHtml(fileRoute(stream, path, change, "history"))}">History (${revisions.length})</a>
			</div>

			<div id="file-panel" class="card"><div class="state-box">Loading…</div></div>
		`;

		const panel = document.getElementById("file-panel");

		if (tab === "history") {
			panel.innerHTML = `<ul class="list">${revisions
				.map((r) => `
					<li class="list-item">
						<a class="row-link" href="${escapeHtml(fileRoute(stream, path, r.change, "content"))}">
							<span class="change-pill">@${r.change}</span>
							<div class="row-main">
								<div class="row-title">${escapeHtml(firstLine(r.description))}</div>
								<div class="row-meta">
									<span class="badge badge-${escapeHtml(r.action)}">${escapeHtml(r.action)}</span>
									<span>${escapeHtml(r.user)}</span>
									<span title="${escapeHtml(formatAbsoluteTime(r.time))}">${escapeHtml(formatRelativeTime(r.time))}</span>
									<span>${formatBytes(r.size)}</span>
								</div>
							</div>
							<span class="count-pill mono">#${r.revision}</span>
						</a>
					</li>
				`)
				.join("")}</ul>`;
			return;
		}

		if (tab === "diff") {
			const diffData = await apiFetch(`api/file/diff?${encodeParams({ stream, path, to: currentRev.change })}`);
			if (token !== state.renderToken) return;
			panel.innerHTML = renderDiffContent(diffData);
			return;
		}

		if (isRemoved) {
			panel.innerHTML = `<div class="state-box">This file was removed at <span class="mono">@${currentRev.change}</span>.</div>`;
			return;
		}

		if (isImagePath(path)) {
			panel.innerHTML = `<div class="image-preview"><img src="${escapeHtml(inlineUrl)}" alt="${escapeHtml(path)}"></div>`;
			return;
		}

		if (!currentRev.isText) {
			panel.innerHTML = `
				<div class="state-box">
					<p><strong>Binary file</strong> (${escapeHtml(currentRev.type)}) · ${formatBytes(currentRev.size)}</p>
					<p class="mono muted" style="font-size:11.5px; word-break:break-all">${escapeHtml(currentRev.contentId)}</p>
					<p style="margin-top:14px"><a class="btn btn-primary" href="${escapeHtml(dlUrl)}" download>Download file</a></p>
				</div>
			`;
			return;
		}

		if (Number(currentRev.size) > INLINE_TEXT_LIMIT) {
			panel.innerHTML = `
				<div class="state-box">
					<p>This text file is ${formatBytes(currentRev.size)}, over the inline preview limit.</p>
					<p style="margin-top:12px"><a class="btn btn-primary" href="${escapeHtml(dlUrl)}" download>Download file</a></p>
				</div>
			`;
			return;
		}

		const text = await apiText(inlineUrl);
		if (token !== state.renderToken) return;

		const lines = text.split(/\r?\n/);
		if (lines.length > 1 && lines[lines.length - 1] === "") {
			lines.pop();
		}
		const rowsHtml = lines
			.map((line, i) => `<tr><td class="ln">${i + 1}</td><td class="code-text">${escapeHtml(line)}</td></tr>`)
			.join("");
		panel.innerHTML = `<div class="code-scroll"><table class="code-table ${state.wrapLines ? "wrap" : ""}" id="code-table"><tbody>${rowsHtml}</tbody></table></div>`;

		const wrapBtn = document.getElementById("wrap-toggle");
		if (wrapBtn) {
			wrapBtn.addEventListener("click", () => {
				state.wrapLines = !state.wrapLines;
				wrapBtn.textContent = state.wrapLines ? "No wrap" : "Wrap";
				const tbl = document.getElementById("code-table");
				if (tbl) tbl.classList.toggle("wrap", state.wrapLines);
			});
		}
	}

	async function renderOpenedView(params, token) {
		setActiveTab("opened");
		const stream = params.get("stream") || state.activeStream;
		if (!stream) {
			el.main.innerHTML = `<div class="card state-box">No streams available.</div>`;
			return;
		}
		renderLoading();
		const data = await apiFetch(`api/opened?${encodeParams({ stream })}`);
		if (token !== state.renderToken) return;

		const items = data.opened || [];
		if (items.length === 0) {
			el.main.innerHTML = `<div class="card state-box">No files are currently opened or locked in <span class="mono">${escapeHtml(stream)}</span>.</div>`;
			return;
		}

		el.main.innerHTML = `
			<div class="toolbar">
				<div class="grow">
					<input type="search" id="opened-filter" placeholder="Filter by path, user, or workspace…">
				</div>
				<span class="count-pill">${items.length} opened</span>
			</div>
			<div class="card"><ul id="opened-list" class="list"></ul></div>
		`;

		const list = document.getElementById("opened-list");
		const filter = document.getElementById("opened-filter");

		function draw(term) {
			const needle = term.toLowerCase();
			const filtered = needle
				? items.filter((it) => `${it.path} ${it.owner} ${it.workspace} ${it.action}`.toLowerCase().includes(needle))
				: items;
			list.innerHTML = filtered
				.map((it) => {
					const lock = it.locked ? `<span class="badge badge-lock">Locked</span>` : "";
					const pending = it.pendingChange ? `p${it.pendingChange}` : "default";
					return `
						<li class="list-item">
							<a class="row-link" href="${escapeHtml(fileRoute(stream, it.path))}">
								<span class="badge badge-${escapeHtml(it.action)}">${escapeHtml(it.action)}</span>
								<div class="row-main">
									<div class="row-title mono" style="font-size:13px">${escapeHtml(it.path)}</div>
									<div class="row-meta">
										<span><strong>${escapeHtml(it.owner)}</strong> @ ${escapeHtml(it.workspace)}</span>
										<span class="mono">${pending}</span>
										${it.baseChange ? `<span class="mono">base @${it.baseChange}</span>` : ""}
										${it.needsResolve ? `<span class="badge badge-Delete">Needs resolve</span>` : ""}
									</div>
								</div>
								${lock}
							</a>
						</li>
					`;
				})
				.join("") || `<li class="state-box">No matching opened files.</li>`;
		}

		draw("");
		filter.addEventListener("input", () => draw(filter.value.trim()));
	}

	async function route() {
		if (state.authRequired && !state.authenticated) {
			showLogin();
			return;
		}
		const token = ++state.renderToken;
		const { path, params } = parseRoute();

		try {
			const changeMatch = /^\/change\/(\d+)$/.exec(path);
			if (changeMatch) {
				await renderChangeDetail(changeMatch[1], token);
			} else if (path === "/files") {
				await renderFilesView(params, token);
			} else if (path === "/file") {
				await renderFileView(params, token);
			} else if (path === "/opened") {
				await renderOpenedView(params, token);
			} else {
				await renderChangesView(params, token);
			}
		} catch (err) {
			if (token === state.renderToken && err.message !== "Authentication required") {
				renderError(err.message || "Failed to load data.");
			}
		}
	}

	el.streamSelect.addEventListener("change", () => {
		state.activeStream = el.streamSelect.value;
		localStorage.setItem("crumb.stream", state.activeStream);
		const { path } = parseRoute();
		if (path === "/files" || path === "/file") {
			window.location.hash = filesRoute(state.activeStream);
		} else if (path === "/opened") {
			window.location.hash = `#/opened?${encodeParams({ stream: state.activeStream })}`;
		} else {
			window.location.hash = `#/changes?${encodeParams({ stream: state.activeStream })}`;
		}
	});

	el.loginForm.addEventListener("submit", async (e) => {
		e.preventDefault();
		const token = el.loginToken.value.trim();
		if (!token) return;
		el.loginSubmit.disabled = true;
		el.loginError.hidden = true;
		try {
			const res = await apiFetch("api/session", {
				method: "POST",
				headers: { "Content-Type": "application/json" },
				body: JSON.stringify({ token }),
			});
			if (!res.authenticated) {
				el.loginError.textContent = "Sign in failed";
				el.loginError.hidden = false;
				return;
			}
			state.authenticated = true;
			state.user = res.user || "";
			el.loginToken.value = "";
			showApp();
			await loadBootstrap();
			await route();
		} catch (err) {
			el.loginError.textContent = err.message || "Sign in failed";
			el.loginError.hidden = false;
		} finally {
			el.loginSubmit.disabled = false;
		}
	});

	el.logoutBtn.addEventListener("click", async () => {
		try {
			await fetch("api/session", { method: "DELETE", credentials: "same-origin" });
		} catch (_) {
			// Ignore network errors on sign out.
		}
		state.authenticated = false;
		state.user = "";
		showLogin();
	});

	async function start() {
		initTheme();
		window.addEventListener("hashchange", route);
		try {
			const session = await apiFetch("api/session");
			state.authRequired = Boolean(session.authRequired);
			state.authenticated = Boolean(session.authenticated);
			state.user = session.user || "";
			if (state.authRequired && !state.authenticated) {
				showLogin();
				return;
			}
			showApp();
			await loadBootstrap();
			await route();
		} catch (err) {
			showApp();
			renderError(err.message || "Could not reach crumbd web API.");
		}
	}

	start();
})();
