(function() {
    var canvas = document.getElementById("graph-canvas");
    if (!canvas) return;

    var ctx = canvas.getContext("2d");
    var statusEl = document.getElementById("graph-status");
    var tooltip = document.getElementById("graph-tooltip");
    var legendEl = document.getElementById("graph-legend");
    var nodes = [];
    var linkGroups = [];
    var view = { scale: 1, x: 0, y: 0, rotation: 0 };
    var baseScale = 1;
    var hovered = null;
    var selectedNode = null;
    var lastTapNode = null;
    var lastTapTime = 0;
    var interaction = null;
    var pointer = null;
    var touchPointers = {};
    var canvasRect = { left: 0, top: 0, width: 0, height: 0 };
    var filterQuery = "";
    var matchedNodes = {};
    var matchedCount = 0;
    var rootNode = null;
    var legendIndexNodes = [];

    var EDGE_STYLES = {
        indexes: {
            colorVar: "--edge-indexes",
            dashed: false,
            arrowSource: false,
            arrowTarget: true,
            label: "indexes: node \u2192 index it belongs to"
        },
        categories: {
            colorVar: "--edge-categories",
            dashed: false,
            arrowSource: false,
            arrowTarget: true,
            label: "categories: node \u2192 classifying category"
        },
        domains: {
            colorVar: "--edge-domains",
            dashed: false,
            arrowSource: false,
            arrowTarget: true,
            label: "domains: node \u2192 domain concept"
        },
        forms: {
            colorVar: "--edge-forms",
            dashed: false,
            arrowSource: false,
            arrowTarget: true,
            label: "forms: node \u2192 writing form"
        },
        genres: {
            colorVar: "--edge-genres",
            dashed: false,
            arrowSource: false,
            arrowTarget: true,
            label: "genres: node \u2192 genre/stance"
        },
        references: {
            colorVar: "--edge-references",
            dashed: true,
            arrowSource: false,
            arrowTarget: true,
            label: "references: referencing node \u2192 referenced concept"
        },
        relatives: {
            colorVar: "--edge-relatives",
            dashed: false,
            arrowSource: true,
            arrowTarget: true,
            label: "relatives: symmetric peer relation"
        }
    };

    function setStatus(message) {
        if (!statusEl) return;
        if (message) {
            statusEl.textContent = message;
            statusEl.hidden = false;
        } else {
            statusEl.hidden = true;
        }
    }

    function decodeTitle(html) {
        var element = document.createElement("textarea");
        element.innerHTML = html || "";
        return element.value;
    }

    function cssVar(name, fallback) {
        var value = getComputedStyle(document.documentElement).getPropertyValue(name).trim();
        return value || fallback;
    }

    function isDarkTheme() {
        var theme = document.documentElement.getAttribute("data-theme");
        if (theme === "dark") return true;
        if (theme === "light") return false;
        return !!(window.matchMedia && window.matchMedia("(prefers-color-scheme: dark)").matches);
    }

    var themeColors = null;
    var drawFrame = null;

    function refreshThemeColors() {
        var dark = isDarkTheme();
        var bg = cssVar("--bg", dark ? "#1c1b19" : "#f8f3e9");
        var fg = cssVar("--fg", dark ? "#f3ede2" : "#2b2a28");
        var muted = cssVar("--muted", dark ? "#b8ad9e" : "#6b6760");
        var edgeColors = {};
        Object.keys(EDGE_STYLES).forEach(function(type) {
            edgeColors[type] = cssVar(EDGE_STYLES[type].colorVar, muted);
        });
        themeColors = { dark: dark, bg: bg, fg: fg, muted: muted, edgeColors: edgeColors };
        return themeColors;
    }

    function scheduleDraw() {
        if (drawFrame !== null) return;
        if (window.requestAnimationFrame) {
            drawFrame = window.requestAnimationFrame(function() {
                drawFrame = null;
                draw();
            });
        } else {
            draw();
        }
    }

    var legendIndexNodes = [];

    function refreshColors() {
        refreshThemeColors();
    }

    function nodeColor(node) {
        var dark = themeColors ? themeColors.dark : isDarkTheme();
        return (dark ? node.colorDark : node.colorLight) || "#2f6b3f";
    }

    function fuzzyMatch(title, query) {
        var ti = 0;
        var qi = 0;
        while (ti < title.length && qi < query.length) {
            if (title[ti] === query[qi]) qi++;
            ti++;
        }
        return qi === query.length;
    }

    function refreshFilterMatches() {
        var normalized = filterQuery.trim().toLowerCase();
        matchedNodes = {};
        matchedCount = 0;
        if (!normalized) return;
        nodes.forEach(function(node) {
            if (fuzzyMatch(node.title.toLowerCase(), normalized)) {
                matchedNodes[node.index] = true;
                matchedCount++;
            }
        });
    }

    function makeElement(tag, className, text) {
        var element = document.createElement(tag);
        if (className) element.className = className;
        if (text !== undefined) element.textContent = text;
        return element;
    }

    function edgeIcon(style) {
        var dash = style.dashed ? ' stroke-dasharray="4 3"' : "";
        var x1 = style.arrowSource ? 6 : 1;
        var x2 = style.arrowTarget ? 22 : 29;
        var parts = ['<svg width="30" height="8" viewBox="0 0 30 8" aria-hidden="true">'];
        parts.push('<line x1="' + x1 + '" y1="4" x2="' + x2 + '" y2="4"' + dash + "></line>");
        if (style.arrowTarget) parts.push('<polygon points="28,4 22,1 22,7"></polygon>');
        if (style.arrowSource) parts.push('<polygon points="2,4 8,1 8,7"></polygon>');
        parts.push("</svg>");
        return parts.join("");
    }

    function renderLegend() {
        if (!legendEl) return;
        while (legendEl.firstChild) legendEl.removeChild(legendEl.firstChild);

        var muted = (themeColors && themeColors.muted) || cssVar("--muted", "#6b6760");

        var nodesSection = makeElement("div", "legend-section");
        nodesSection.appendChild(makeElement("h2", null, "Nodes"));

        nodesSection.appendChild(
            makeElement(
                "p",
                "legend-note",
                "Node color = its index color; multi-index nodes average their index colors; descendants without a direct index derive from their lowest ancestor index."
            )
        );
        var groupRow = makeElement("div", "legend-items");
        legendIndexNodes.forEach(function(indexNode) {
            var item = makeElement("span", "legend-item");
            var swatch = makeElement("span", "legend-swatch");
            swatch.style.background = nodeColor(indexNode);
            item.appendChild(swatch);
            item.appendChild(document.createTextNode(indexNode.id));
            groupRow.appendChild(item);
        });
        nodesSection.appendChild(groupRow);
        legendEl.appendChild(nodesSection);

        var relSection = makeElement("div", "legend-section");
        relSection.appendChild(makeElement("h2", null, "Relationships"));
        relSection.appendChild(
            makeElement(
                "p",
                "legend-note",
                "Arrowheads show semantic direction. Parallel colored lines show multiple relation types on the same pair."
            )
        );
        var relRow = makeElement("div", "legend-items");
        Object.keys(EDGE_STYLES).forEach(function(type) {
            var style = EDGE_STYLES[type];
            var item = makeElement("span", "legend-item");
            var swatch = makeElement("span", "legend-edge-swatch");
            swatch.style.color = (themeColors && themeColors.edgeColors && themeColors.edgeColors[type]) || cssVar(style.colorVar, muted);
            swatch.innerHTML = edgeIcon(style);
            item.appendChild(swatch);
            item.appendChild(document.createTextNode(style.label));
            relRow.appendChild(item);
        });
        relSection.appendChild(relRow);
        legendEl.appendChild(relSection);
    }

    function screenToWorld(sx, sy) {
        var rx = (sx - view.x) / view.scale;
        var ry = (sy - view.y) / view.scale;
        var cos = Math.cos(view.rotation || 0);
        var sin = Math.sin(view.rotation || 0);
        return {
            x: rx * cos + ry * sin,
            y: -rx * sin + ry * cos
        };
    }

    function applyRotation(rotation, anchorWorld, anchorScreen) {
        view.rotation = rotation;
        var cos = Math.cos(rotation);
        var sin = Math.sin(rotation);
        var rx = (anchorWorld.x * cos - anchorWorld.y * sin) * view.scale;
        var ry = (anchorWorld.x * sin + anchorWorld.y * cos) * view.scale;
        view.x = anchorScreen.x - rx;
        view.y = anchorScreen.y - ry;
    }

    function fitView() {
        if (!nodes.length) return;
        var width = canvasRect.width;
        var height = canvasRect.height;
        if (!width || !height) return;

        if (rootNode) {
            rootNode.x = 0;
            rootNode.y = 0;
        }
        var center = rootNode || nodes[0];
        var maxRadius = 1;
        nodes.forEach(function(node) {
            var dx = node.x - center.x;
            var dy = node.y - center.y;
            var distance = Math.sqrt(dx * dx + dy * dy);
            if (distance > maxRadius) maxRadius = distance;
        });

        var pad = 36;
        var scale = Math.min((width - 2 * pad) / (2 * maxRadius), (height - 2 * pad) / (2 * maxRadius));
        scale = Math.max(0.2, Math.min(scale, 3));
        view.scale = scale;
        baseScale = scale;
        var cos = Math.cos(view.rotation || 0);
        var sin = Math.sin(view.rotation || 0);
        var centerX = (center.x * cos - center.y * sin) * scale;
        var centerY = (center.x * sin + center.y * cos) * scale;
        view.x = width / 2 - centerX;
        view.y = height / 2 - centerY;
    }

    function refreshCanvasRect() {
        var rect = canvas.getBoundingClientRect();
        canvasRect = { left: rect.left, top: rect.top, width: rect.width, height: rect.height };
        return canvasRect;
    }

    function resize() {
        var rect = refreshCanvasRect();
        if (!rect.width || !rect.height) return;
        var dpr = Math.min(window.devicePixelRatio || 1, 2);
        canvas.width = Math.round(rect.width * dpr);
        canvas.height = Math.round(rect.height * dpr);
        ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
        fitView();
    }

    function draw() {
        var width = canvasRect.width;
        var height = canvasRect.height;
        if (!width || !height) return;

        ctx.clearRect(0, 0, width, height);

        var colors = themeColors || refreshThemeColors();
        var fg = colors.fg;
        var muted = colors.muted;
        var bg = colors.bg;
        var edgeColors = colors.edgeColors;

        var cos = Math.cos(view.rotation || 0);
        var sin = Math.sin(view.rotation || 0);
        var zoomScale = baseScale > 0 ? view.scale / baseScale : 1;
        nodes.forEach(function(node) {
            var rx = node.x * cos - node.y * sin;
            var ry = node.x * sin + node.y * cos;
            node._sx = rx * view.scale + view.x;
            node._sy = ry * view.scale + view.y;
            node._radius = node._baseRadius * zoomScale;
        });

        var active =
            hovered ||
            (interaction && interaction.mode === "node" ? interaction.node : null) ||
            selectedNode;
        var filterActive = filterQuery.trim().length > 0;
        var connected = null;
        if (active) {
            connected = {};
            connected[active.index] = true;
            linkGroups.forEach(function(group) {
                if (group.source === active) connected[group.target.index] = true;
                if (group.target === active) connected[group.source.index] = true;
            });
        }

        var lineBatches = {};
        linkGroups.forEach(function(group) {
            var source = group.source;
            var target = group.target;
            var dx = target._sx - source._sx;
            var dy = target._sy - source._sy;
            var length = Math.sqrt(dx * dx + dy * dy);
            if (length < 0.5) return;

            var ux = dx / length;
            var uy = dy / length;
            var px = -uy;
            var py = ux;
            var activeEdge = active && (source === active || target === active);
            var count = group.types.length;

            var alpha = 0.3;
            var lineWidth = 1.1;
            if (active) {
                if (activeEdge) {
                    alpha = 1;
                    lineWidth = 2.2;
                } else {
                    alpha = 0.04;
                }
            } else if (filterActive) {
                var bothMatched = matchedNodes[source.index] && matchedNodes[target.index];
                alpha = bothMatched ? 0.65 : 0.035;
                lineWidth = bothMatched ? 1.6 : 1.1;
            }

            group.types.forEach(function(type, index) {
                    var style = EDGE_STYLES[type];
                    if (!style) return;
                    var offset = (index - (count - 1) / 2) * 2.4;
                    var arrowLength = Math.min(8, Math.max(4, length * 0.25));
                    var sourceTipX = source._sx + px * offset + ux * (source._radius + 3);
                    var sourceTipY = source._sy + py * offset + uy * (source._radius + 3);
                    var targetTipX = target._sx + px * offset - ux * (target._radius + 3);
                    var targetTipY = target._sy + py * offset - uy * (target._radius + 3);
                    var startX = sourceTipX;
                    var startY = sourceTipY;
                    var endX = targetTipX;
                    var endY = targetTipY;

                    if (style.arrowSource) {
                        startX += ux * arrowLength;
                        startY += uy * arrowLength;
                    }
                    if (style.arrowTarget) {
                        endX -= ux * arrowLength;
                        endY -= uy * arrowLength;
                    }
                    if (length <= arrowLength * 2 + 3) return;

                    var batchKey = type + "|" + alpha + "|" + lineWidth;
                    var batch = lineBatches[batchKey];
                    if (!batch) {
                        batch = lineBatches[batchKey] = {
                            type: type,
                            alpha: alpha,
                            lineWidth: lineWidth,
                            lines: [],
                            arrows: []
                        };
                    }
                    batch.lines.push(startX, startY, endX, endY);

                    if (style.arrowTarget) {
                        var targetAngle = Math.atan2(uy, ux);
                        batch.arrows.push(
                            targetTipX,
                            targetTipY,
                            targetTipX - arrowLength * Math.cos(targetAngle - 0.45),
                            targetTipY - arrowLength * Math.sin(targetAngle - 0.45),
                            targetTipX - arrowLength * Math.cos(targetAngle + 0.45),
                            targetTipY - arrowLength * Math.sin(targetAngle + 0.45)
                        );
                    }
                    if (style.arrowSource) {
                        var sourceAngle = Math.atan2(-uy, -ux);
                        batch.arrows.push(
                            sourceTipX,
                            sourceTipY,
                            sourceTipX - arrowLength * Math.cos(sourceAngle - 0.45),
                            sourceTipY - arrowLength * Math.sin(sourceAngle - 0.45),
                            sourceTipX - arrowLength * Math.cos(sourceAngle + 0.45),
                            sourceTipY - arrowLength * Math.sin(sourceAngle + 0.45)
                        );
                    }
                });
            });

            Object.keys(lineBatches).forEach(function(key) {
                var batch = lineBatches[key];
                var style = EDGE_STYLES[batch.type];
                var color = edgeColors[batch.type];
                ctx.globalAlpha = batch.alpha;
                ctx.strokeStyle = color;
                ctx.fillStyle = color;
                ctx.lineWidth = batch.lineWidth;
                ctx.setLineDash(style.dashed ? [5, 3] : []);
                ctx.beginPath();
                var lines = batch.lines;
                for (var i = 0; i < lines.length; i += 4) {
                    ctx.moveTo(lines[i], lines[i + 1]);
                    ctx.lineTo(lines[i + 2], lines[i + 3]);
                }
                ctx.stroke();
                ctx.setLineDash([]);

                var arrows = batch.arrows;
                if (arrows.length) {
                    ctx.beginPath();
                    for (var j = 0; j < arrows.length; j += 6) {
                        ctx.moveTo(arrows[j], arrows[j + 1]);
                        ctx.lineTo(arrows[j + 2], arrows[j + 3]);
                        ctx.lineTo(arrows[j + 4], arrows[j + 5]);
                        ctx.closePath();
                    }
                    ctx.fill();
                }
            });
        nodes.forEach(function(node) {
            var isActive = node === active;
            var isConnected = connected && connected[node.index];
            var isMatch = filterActive && matchedNodes[node.index];
            var nodeAlpha = 1;
            if (active) nodeAlpha = isConnected ? 1 : 0.28;
            else if (filterActive) nodeAlpha = isMatch ? 1 : 0.14;
            ctx.globalAlpha = nodeAlpha;
            ctx.beginPath();
            ctx.arc(node._sx, node._sy, node._radius * (isActive ? 1.5 : isMatch ? 1.3 : 1), 0, Math.PI * 2);
            ctx.fillStyle = nodeColor(node);
            ctx.fill();
            if (isMatch) {
                ctx.lineWidth = 1.5;
                ctx.strokeStyle = fg;
                ctx.stroke();
            }
            if (isActive) {
                ctx.lineWidth = 2;
                ctx.strokeStyle = bg;
                ctx.stroke();
            }
            ctx.lineWidth = 1;
            ctx.strokeStyle = colors.fg;
            ctx.stroke();
        });

        var labelNodes = [];
        var labelSet = {};
        function addLabel(node) {
            if (!labelSet[node.index]) {
                labelSet[node.index] = true;
                labelNodes.push(node);
            }
        }
        if (active && connected) {
            var connectedCount = Object.keys(connected).length;
            if (connectedCount <= 25) {
                nodes.forEach(function(node) {
                    if (connected[node.index]) addLabel(node);
                });
            } else {
                addLabel(active);
            }
        }
        if (filterActive && matchedCount > 0 && matchedCount <= 50) {
            nodes.forEach(function(node) {
                if (matchedNodes[node.index]) addLabel(node);
            });
        }

        if (labelNodes.length) {
            ctx.font = "12px Georgia, 'Times New Roman', serif";
            ctx.textBaseline = "middle";
            labelNodes.forEach(function(node) {
                var text = node.title;
                var textWidth = ctx.measureText(text).width;
                var left = node._sx + 9;
                if (left + textWidth > width - 4) left = node._sx - 9 - textWidth;
                var top = node._sy;
                ctx.globalAlpha = 0.85;
                ctx.fillStyle = bg;
                ctx.fillRect(left - 2, top - 8, textWidth + 4, 16);
                ctx.globalAlpha = 1;
                ctx.fillStyle = node === active || matchedNodes[node.index] ? fg : muted;
                ctx.fillText(text, left, top);
            });
        }

        ctx.globalAlpha = 1;
    }

    function findNodeAt(x, y) {
        for (var i = nodes.length - 1; i >= 0; i--) {
            var node = nodes[i];
            var dx = x - node._sx;
            var dy = y - node._sy;
            var hitRadius = Math.max(10, node._radius + 4);
            if (dx * dx + dy * dy <= hitRadius * hitRadius) return node;
        }
        return null;
    }

    function updateTooltip() {
        if (!tooltip) return;
        var active = hovered || (interaction && interaction.mode === "node" ? interaction.node : null);
        if (!active || !pointer) {
            if (!tooltip.hidden) tooltip.hidden = true;
            return;
        }
        tooltip.textContent =
            active.title +
            (active.group ? " - " + active.group : "") +
            " (" +
            active.degree +
            (active.degree === 1 ? " connection" : " connections") +
            (active.descendantCount ? ", " + active.descendantCount + " descendants" : "") +
            ")";
        tooltip.style.left = pointer.x + "px";
        tooltip.style.top = pointer.y + "px";
        tooltip.hidden = false;
    }

    function setHovered(node) {
        if (hovered === node) return;
        hovered = node;
        canvas.style.cursor = node ? "pointer" : "grab";
        updateTooltip();
        scheduleDraw();
    }

    function activateNode(node, pointerType) {
        if (!node) return;
        var now = Date.now();
        var threshold = pointerType === "touch" ? 350 : 500;
        if (lastTapNode === node && now - lastTapTime <= threshold) {
            lastTapNode = null;
            lastTapTime = 0;
            if (node.url) window.location.href = node.url;
            return;
        }
        selectedNode = selectedNode === node ? null : node;
        lastTapNode = node;
        lastTapTime = now;
        scheduleDraw();
    }

    function pointerPosition(event) {
        return { x: event.clientX - canvasRect.left, y: event.clientY - canvasRect.top };
    }

    function init(data) {
        nodes = (data.nodes || []).map(function(node, index) {
            return {
                id: node.id,
                title: decodeTitle(node.title),
                url: node.url,
                group: node.group || "root",
                depth: node.depth || 0,
                index: index,
                degree: node.degree || 0,
                descendantCount: node.descendantCount || 0,
                x: node.x || 0,
                y: node.y || 0,
                _baseRadius: node.radius || 3.5,
                _radius: node.radius || 3.5,
                colorLight: node.colorLight,
                colorDark: node.colorDark
            };
        });

        var byId = {};
        nodes.forEach(function(node) {
            byId[node.id] = node;
        });

        rootNode = (data.root && byId[data.root]) || null;
        if (!rootNode) {
            for (var i = 0; i < nodes.length; i++) {
                if (nodes[i].url === "/" || nodes[i].id === "root") {
                    rootNode = nodes[i];
                    break;
                }
            }
            if (!rootNode && nodes.length) rootNode = nodes[0];
        }

        linkGroups = [];
        (data.links || []).forEach(function(link) {
            var source = byId[link.source];
            var target = byId[link.target];
            if (!source || !target) return;
            var types = [];
            (link.types || []).forEach(function(type) {
                if (EDGE_STYLES[type] && types.indexOf(type) === -1) types.push(type);
            });
            if (types.length) linkGroups.push({ source: source, target: target, types: types });
        });

        legendIndexNodes = [];
        (data.legendIndexNodes || []).forEach(function(id) {
            if (byId[id]) legendIndexNodes.push(byId[id]);
        });

        resize();
        refreshColors();
        refreshFilterMatches();
        renderLegend();
        setStatus("");
        draw();
    }

    function touchPointList() {
        var points = [];
        Object.keys(touchPointers).forEach(function(id) {
            points.push(touchPointers[id]);
        });
        return points;
    }

    function startPointerInteraction(point, isRotate) {
        var node = findNodeAt(point.x, point.y);

        if (isRotate) {
            var rect = canvas.getBoundingClientRect();
            var center = { x: rect.width / 2, y: rect.height / 2 };
            setHovered(null);
            lastTapNode = null;
            lastTapTime = 0;
            interaction = {
                mode: "rotate",
                startX: point.x,
                startY: point.y,
                startAngle: Math.atan2(point.y - center.y, point.x - center.x),
                rotation: view.rotation || 0,
                anchorWorld: screenToWorld(center.x, center.y),
                center: center,
                moved: false
            };
        } else if (node) {
            var world = screenToWorld(point.x, point.y);
            interaction = {
                mode: "node",
                node: node,
                startX: point.x,
                startY: point.y,
                offsetX: node.x - world.x,
                offsetY: node.y - world.y,
                moved: false
            };
        } else {
            setHovered(null);
            lastTapNode = null;
            lastTapTime = 0;
            interaction = {
                mode: "pan",
                startX: point.x,
                startY: point.y,
                viewX: view.x,
                viewY: view.y,
                moved: false
            };
        }
        canvas.classList.add("is-dragging");
    }

    function updateSinglePointerInteraction(point) {
        if (!interaction) return;
        var dx = point.x - interaction.startX;
        var dy = point.y - interaction.startY;
        if (Math.abs(dx) + Math.abs(dy) > 3 && !interaction.moved) {
            interaction.moved = true;
            if (interaction.mode === "node") {
                lastTapNode = null;
                lastTapTime = 0;
            }
        }

        if (interaction.mode === "node") {
            var world = screenToWorld(point.x, point.y);
            interaction.node.x = world.x + interaction.offsetX;
            interaction.node.y = world.y + interaction.offsetY;
        } else if (interaction.mode === "rotate") {
            var center = interaction.center;
            var angle = Math.atan2(point.y - center.y, point.x - center.x);
            applyRotation(interaction.rotation + (angle - interaction.startAngle), interaction.anchorWorld, center);
        } else {
            view.x = interaction.viewX + dx;
            view.y = interaction.viewY + dy;
        }
        updateTooltip();
        scheduleDraw();
    }

    function beginTouchGesture() {
        var points = touchPointList();
        if (points.length < 2) return;
        lastTapNode = null;
        lastTapTime = 0;
        var first = points[0];
        var second = points[1];
        var dx = second.x - first.x;
        var dy = second.y - first.y;
        var distance = Math.sqrt(dx * dx + dy * dy);
        if (distance < 1) distance = 1;
        var midpoint = { x: (first.x + second.x) / 2, y: (first.y + second.y) / 2 };

        setHovered(null);
        interaction = {
            mode: "touch-gesture",
            startDistance: distance,
            startAngle: Math.atan2(dy, dx),
            anchorWorld: screenToWorld(midpoint.x, midpoint.y),
            viewScale: view.scale,
            viewRotation: view.rotation || 0,
            moved: true
        };
        canvas.classList.add("is-dragging");
    }

    function updateTouchGesture() {
        if (!interaction || interaction.mode !== "touch-gesture") return;
        var points = touchPointList();
        if (points.length < 2) return;
        var first = points[0];
        var second = points[1];
        var dx = second.x - first.x;
        var dy = second.y - first.y;
        var distance = Math.sqrt(dx * dx + dy * dy);
        if (distance < 1) distance = 1;
        var midpoint = { x: (first.x + second.x) / 2, y: (first.y + second.y) / 2 };

        var scale = Math.max(0.2, Math.min(5, interaction.viewScale * (distance / interaction.startDistance)));
        var rotation = interaction.viewRotation + (Math.atan2(dy, dx) - interaction.startAngle);
        view.scale = scale;
        view.rotation = rotation;

        var cos = Math.cos(rotation);
        var sin = Math.sin(rotation);
        var rx = (interaction.anchorWorld.x * cos - interaction.anchorWorld.y * sin) * scale;
        var ry = (interaction.anchorWorld.x * sin + interaction.anchorWorld.y * cos) * scale;
        view.x = midpoint.x - rx;
        view.y = midpoint.y - ry;
        scheduleDraw();
    }

    canvas.addEventListener("pointerdown", function(event) {
        refreshCanvasRect();
        if (event.pointerType === "touch") {
            event.preventDefault();
            var touchPoint = pointerPosition(event);
            pointer = touchPoint;
            if (canvas.setPointerCapture) canvas.setPointerCapture(event.pointerId);
            touchPointers[event.pointerId] = touchPoint;
            var touchCount = Object.keys(touchPointers).length;
            if (touchCount === 1) {
                startPointerInteraction(touchPoint, false);
            } else if (touchCount === 2) {
                beginTouchGesture();
            }
            return;
        }
        if (event.button !== undefined && event.button !== 0 && event.button !== 2) return;
        var point = pointerPosition(event);
        pointer = point;
        if (canvas.setPointerCapture) canvas.setPointerCapture(event.pointerId);
        startPointerInteraction(point, event.shiftKey || event.button === 2);
        event.preventDefault();
    });

    canvas.addEventListener("contextmenu", function(event) {
        event.preventDefault();
    });

    canvas.addEventListener("pointermove", function(event) {
        var point = pointerPosition(event);
        if (event.pointerType === "touch" || touchPointers[event.pointerId]) {
            if (!touchPointers[event.pointerId]) return;
            touchPointers[event.pointerId] = point;
            pointer = point;
            if (interaction && interaction.mode === "touch-gesture") {
                if (Object.keys(touchPointers).length >= 2) updateTouchGesture();
                return;
            }
            if (Object.keys(touchPointers).length === 1 && interaction) {
                updateSinglePointerInteraction(point);
            }
            return;
        }

        pointer = point;
        if (interaction) {
            updateSinglePointerInteraction(point);
            return;
        }

        var node = findNodeAt(point.x, point.y);
        setHovered(node);
        updateTooltip();
    });

    function endInteraction(event) {
        var point = pointerPosition(event);
        pointer = point;
        if (interaction && interaction.mode === "node" && !interaction.moved) {
            var node = interaction.node;
            interaction = null;
            canvas.classList.remove("is-dragging");
            activateNode(node, event.pointerType);
            return;
        }
        interaction = null;
        canvas.classList.remove("is-dragging");
        setHovered(findNodeAt(point.x, point.y));
        updateTooltip();
    }

    function finishTouchPointer(event, cancelled) {
        var id = event.pointerId;
        if (!touchPointers[id]) return;
        var point = pointerPosition(event);
        delete touchPointers[id];
        var remaining = touchPointList();
        pointer = point;

        if (interaction && interaction.mode === "touch-gesture") {
            if (cancelled) {
                interaction = null;
                canvas.classList.remove("is-dragging");
                pointer = null;
                updateTooltip();
                scheduleDraw();
                return;
            }
            if (remaining.length >= 2) {
                beginTouchGesture();
                return;
            }
            if (remaining.length === 1) {
                var remainingPoint = remaining[0];
                pointer = remainingPoint;
                interaction = {
                    mode: "pan",
                    startX: remainingPoint.x,
                    startY: remainingPoint.y,
                    viewX: view.x,
                    viewY: view.y,
                    moved: true
                };
                return;
            }
            interaction = null;
            canvas.classList.remove("is-dragging");
            pointer = null;
            updateTooltip();
            scheduleDraw();
            return;
        }

        if (remaining.length > 0) return;
        var finished = interaction;
        interaction = null;
        canvas.classList.remove("is-dragging");
        if (!cancelled && finished && finished.mode === "node" && !finished.moved) {
            pointer = null;
            updateTooltip();
            activateNode(finished.node, event.pointerType);
            return;
        }
        pointer = null;
        updateTooltip();
        scheduleDraw();
    }

    canvas.addEventListener("pointerup", function(event) {
        if (event.pointerType === "touch" || touchPointers[event.pointerId]) {
            event.preventDefault();
            finishTouchPointer(event, false);
            return;
        }
        endInteraction(event);
    });
    canvas.addEventListener("pointercancel", function(event) {
        if (event.pointerType === "touch" || touchPointers[event.pointerId]) {
            finishTouchPointer(event, true);
            return;
        }
        interaction = null;
        canvas.classList.remove("is-dragging");
        updateTooltip();
        scheduleDraw();
    });
    canvas.addEventListener("pointerleave", function(event) {
        if (event.pointerType === "touch") return;
        if (interaction) return;
        pointer = null;
        setHovered(null);
        updateTooltip();
    });

    canvas.addEventListener("wheel", function(event) {
        event.preventDefault();
        var point = pointerPosition(event);
        var world = screenToWorld(point.x, point.y);
        var factor = event.deltaY < 0 ? 1.12 : 1 / 1.12;
        view.scale = Math.max(0.2, Math.min(5, view.scale * factor));
        var cos = Math.cos(view.rotation || 0);
        var sin = Math.sin(view.rotation || 0);
        var rx = (world.x * cos - world.y * sin) * view.scale;
        var ry = (world.x * sin + world.y * cos) * view.scale;
        view.x = point.x - rx;
        view.y = point.y - ry;
        scheduleDraw();
    }, { passive: false });

    var filterInput = document.getElementById("graph-search");
    if (filterInput) {
        filterInput.addEventListener("input", function() {
            filterQuery = filterInput.value;
            refreshFilterMatches();
            scheduleDraw();
        });
    }

    var legendToggle = document.getElementById("graph-legend-toggle");
    if (legendToggle && legendEl) {
        legendToggle.addEventListener("click", function() {
            var collapsed = !legendEl.hidden;
            legendEl.hidden = collapsed;
            legendToggle.setAttribute("aria-expanded", collapsed ? "false" : "true");
            legendToggle.textContent = collapsed ? "Legend" : "Hide legend";
        });
    }

    window.addEventListener("resize", function() {
        resize();
        scheduleDraw();
    });
    window.addEventListener("scroll", refreshCanvasRect, { passive: true });

    function redrawTheme() {
        refreshColors();
        renderLegend();
        scheduleDraw();
    }

    if (window.MutationObserver) {
        new MutationObserver(redrawTheme).observe(document.documentElement, {
            attributes: true,
            attributeFilter: ["data-theme"]
        });
    }

    if (window.matchMedia) {
        var media = window.matchMedia("(prefers-color-scheme: dark)");
        var onThemeChange = function() { redrawTheme(); };
        if (media.addEventListener) media.addEventListener("change", onThemeChange);
        else if (media.addListener) media.addListener(onThemeChange);
    }

    fetch("/assets/graph.json")
        .then(function(response) {
            if (!response.ok) throw new Error("Failed to load graph data");
            return response.json();
        })
        .then(init)
        .catch(function(error) {
            setStatus("Failed to load graph data");
            if (window.console) console.error(error);
        });
})();
