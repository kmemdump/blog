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
    var hovered = null;
    var interaction = null;
    var pointer = null;
    var touchPointers = {};
    var canvasRect = { left: 0, top: 0, width: 0, height: 0 };
    var filterQuery = "";
    var matchedNodes = {};
    var matchedCount = 0;
    var rootNode = null;
    var indexChildren = {};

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

    function uniqueGroups() {
        var seen = {};
        nodes.forEach(function(node) {
            if (node.group) seen[node.group] = true;
        });
        return Object.keys(seen).sort();
    }

    var groupColorMap = {};
    var nodeColorMap = {};
    var indexColorMap = {};
    var indexNodes = [];
    var groupParents = {};
    var groupChildren = {};
    var groupDepths = {};
    var TOP_COLORS_LIGHT = [
        "#1d4ed8",
        "#c2410c",
        "#7e22ce",
        "#15803d",
        "#b91c1c",
        "#0f766e",
        "#a21caf",
        "#a16207",
        "#0e7490",
        "#4338ca",
        "#be185d",
        "#4d7c0f",
        "#0369a1"
    ];
    var TOP_COLORS_DARK = [
        "#60a5fa",
        "#fb923c",
        "#c084fc",
        "#4ade80",
        "#f87171",
        "#2dd4bf",
        "#e879f9",
        "#fbbf24",
        "#22d3ee",
        "#818cf8",
        "#f472b6",
        "#a3e635",
        "#38bdf8"
    ];
    var ROOT_COLOR_LIGHT = "#7f1d1d";
    var ROOT_COLOR_DARK = "#dc2626";

    function buildGroupHierarchy() {
        var groups = uniqueGroups();
        var byNodeId = {};
        nodes.forEach(function(node) {
            byNodeId[node.id] = node;
        });

        groupParents = {};
        groupChildren = {};
        groupDepths = {};
        groups.forEach(function(group) {
            groupChildren[group] = [];
        });

        groups.forEach(function(group) {
            var node = byNodeId[group];
            if (!node) return;
            var parent = null;
            for (var i = 0; i < linkGroups.length; i++) {
                var linkGroup = linkGroups[i];
                if (linkGroup.source === node && linkGroup.types.indexOf("indexes") !== -1) {
                    parent = linkGroup.target.id;
                    break;
                }
            }
            if (parent && parent !== group && groups.indexOf(parent) !== -1) {
                groupParents[group] = parent;
                groupChildren[parent].push(group);
            }
        });

        Object.keys(groupChildren).forEach(function(group) {
            groupChildren[group].sort();
        });

        function measureDepth(group, depth) {
            if (groupDepths[group] !== undefined) return;
            groupDepths[group] = depth;
            groupChildren[group].forEach(function(child) {
                measureDepth(child, depth + 1);
            });
        }

        groups
            .filter(function(group) {
                return !groupParents[group];
            })
            .sort()
            .forEach(function(group) {
                measureDepth(group, 0);
            });
        groups.forEach(function(group) {
            if (groupDepths[group] === undefined) groupDepths[group] = 0;
        });
    }

    function hexToRgb(hex) {
        var value = hex.charAt(0) === "#" ? hex.substring(1) : hex;
        if (value.length === 3) {
            value = value.charAt(0) + value.charAt(0) + value.charAt(1) + value.charAt(1) + value.charAt(2) + value.charAt(2);
        }
        return [parseInt(value.substring(0, 2), 16), parseInt(value.substring(2, 4), 16), parseInt(value.substring(4, 6), 16)];
    }

    function rgbToHsl(rgb) {
        var r = rgb[0] / 255;
        var g = rgb[1] / 255;
        var b = rgb[2] / 255;
        var max = Math.max(r, g, b);
        var min = Math.min(r, g, b);
        var h = 0;
        var s = 0;
        var l = (max + min) / 2;
        if (max !== min) {
            var d = max - min;
            s = l > 0.5 ? d / (2 - max - min) : d / (max + min);
            if (max === r) h = (g - b) / d + (g < b ? 6 : 0);
            else if (max === g) h = (b - r) / d + 2;
            else h = (r - g) / d + 4;
            h /= 6;
        }
        return { h: h * 360, s: s * 100, l: l * 100 };
    }

    function hslToHex(h, s, l) {
        var hue = ((h % 360) + 360) % 360 / 360;
        var sat = Math.max(0, Math.min(100, s)) / 100;
        var light = Math.max(0, Math.min(100, l)) / 100;
        var r;
        var g;
        var b;
        if (sat === 0) {
            r = g = b = light;
        } else {
            function hueToRgb(p, q, t) {
                if (t < 0) t += 1;
                if (t > 1) t -= 1;
                if (t < 1 / 6) return p + (q - p) * 6 * t;
                if (t < 1 / 2) return q;
                if (t < 2 / 3) return p + (q - p) * (2 / 3 - t) * 6;
                return p;
            }
            var q = light < 0.5 ? light * (1 + sat) : light + sat - light * sat;
            var p = 2 * light - q;
            r = hueToRgb(p, q, hue + 1 / 3);
            g = hueToRgb(p, q, hue);
            b = hueToRgb(p, q, hue - 1 / 3);
        }
        function toHex(value) {
            var byte = Math.round(Math.max(0, Math.min(1, value)) * 255);
            return (byte < 16 ? "0" : "") + byte.toString(16);
        }
        return "#" + toHex(r) + toHex(g) + toHex(b);
    }

    function relativeLuminance(hex) {
        var rgb = hexToRgb(hex);
        var channels = rgb.map(function(channel) {
            var value = channel / 255;
            return value <= 0.04045 ? value / 12.92 : Math.pow((value + 0.055) / 1.055, 2.4);
        });
        return 0.2126 * channels[0] + 0.7152 * channels[1] + 0.0722 * channels[2];
    }

    function contrastRatio(hexA, hexB) {
        var lumA = relativeLuminance(hexA);
        var lumB = relativeLuminance(hexB);
        var lighter = Math.max(lumA, lumB);
        var darker = Math.min(lumA, lumB);
        return (lighter + 0.05) / (darker + 0.05);
    }

    function deriveGroupColor(parentHex, siblingIndex, siblingCount, dark, bgHex) {
        var hsl = rgbToHsl(hexToRgb(parentHex));
        var spread = siblingCount > 1 ? Math.min(60, (siblingCount - 1) * 15) : 0;
        var hueOffset = siblingCount > 1 ? -spread / 2 + (siblingIndex * spread) / (siblingCount - 1) : 0;
        var lightOffset = siblingCount > 1 ? (siblingIndex - (siblingCount - 1) / 2) * (dark ? 3 : -3) : 0;
        var hue = hsl.h + hueOffset;
        var saturation = Math.max(26, Math.min(90, hsl.s * 0.75));
        var lightness = hsl.l + lightOffset + (dark ? 3 : -4);
        lightness = Math.max(dark ? 58 : 28, Math.min(dark ? 78 : 42, lightness));
        var color = hslToHex(hue, saturation, lightness);

        var guard = 0;
        while (contrastRatio(color, bgHex) < 4.5 && guard < 30) {
            lightness += dark ? 1.5 : -1.5;
            color = hslToHex(hue, saturation, lightness);
            guard++;
        }
        return color;
    }

    function averageHexColors(colors) {
        if (!colors.length) return "#2f6b3f";
        var r = 0;
        var g = 0;
        var b = 0;
        colors.forEach(function(hex) {
            var rgb = hexToRgb(hex);
            r += rgb[0];
            g += rgb[1];
            b += rgb[2];
        });
        var count = colors.length;
        function channel(value) {
            var hex = Math.round(value / count).toString(16);
            return hex.length < 2 ? "0" + hex : hex;
        }
        return "#" + channel(r) + channel(g) + channel(b);
    }

    function isLegendIndexNode(node) {
        if (!node) return false;
        if (node === rootNode || node.id === "root") return true;
        return !!(node._categories && node._categories.indexOf("index") !== -1);
    }

    function findLowestAncestorIndexNode(node, nodeByUrl) {
        var url = node.url || "";
        while (url && url !== "/") {
            if (url.charAt(url.length - 1) === "/") url = url.slice(0, -1);
            var slash = url.lastIndexOf("/");
            if (slash < 0) break;
            url = url.slice(0, slash + 1);
            var ancestor = nodeByUrl[url];
            if (ancestor && ancestor !== node && isLegendIndexNode(ancestor)) return ancestor;
            if (url === "/") break;
        }
        return rootNode;
    }

    function deriveColorFromAncestor(ancestorColor, steps, dark, bgHex) {
        var color = ancestorColor;
        var count = Math.max(1, steps);
        for (var i = 0; i < count; i++) {
            color = deriveGroupColor(color, 0, 1, dark, bgHex);
        }
        return color;
    }

    function refreshColors() {
        var theme = refreshThemeColors();
        var dark = theme.dark;
        var bgHex = theme.bg;
        var topPalette = dark ? TOP_COLORS_DARK : TOP_COLORS_LIGHT;
        nodeColorMap = {};
        indexColorMap = {};

        indexNodes = nodes
            .filter(function(node) {
                return node._isIndexTarget;
            })
            .sort(function(a, b) {
                var depthA = a._layoutDepth || 0;
                var depthB = b._layoutDepth || 0;
                if (depthA !== depthB) return depthA - depthB;
                return a.id < b.id ? -1 : a.id > b.id ? 1 : 0;
            });

        if (!indexNodes.length) {
            nodes.forEach(function(node) {
                nodeColorMap[node.id] = topPalette[0];
            });
            return;
        }

        var topIndexNodes = indexNodes.filter(function(node) {
            return (node._layoutDepth || 0) <= 1;
        });
        topIndexNodes.forEach(function(node, index) {
            indexColorMap[node.id] = topPalette[index % topPalette.length];
        });
        if (rootNode && indexColorMap[rootNode.id]) {
            indexColorMap[rootNode.id] = dark ? ROOT_COLOR_DARK : ROOT_COLOR_LIGHT;
        }

        var deeperIndexNodes = indexNodes.filter(function(node) {
            return (node._layoutDepth || 0) > 1;
        });
        var deeperGroups = {};
        deeperIndexNodes.forEach(function(node) {
            var parent = null;
            for (var i = 0; i < node._indexTargets.length; i++) {
                var target = node._indexTargets[i];
                if (indexColorMap[target.id]) {
                    parent = target.id;
                    break;
                }
            }
            if (!parent && node._indexTargets.length) parent = node._indexTargets[0].id;
            if (!parent) {
                indexColorMap[node.id] = topPalette[0];
                return;
            }
            if (!deeperGroups[parent]) deeperGroups[parent] = [];
            deeperGroups[parent].push(node);
        });

        var guard = 0;
        var unresolved = deeperIndexNodes.filter(function(node) {
            return !indexColorMap[node.id];
        });
        while (unresolved.length && guard < 20) {
            var progressed = false;
            Object.keys(deeperGroups).forEach(function(parentId) {
                if (!indexColorMap[parentId]) return;
                var children = deeperGroups[parentId];
                children.forEach(function(node, index) {
                    if (indexColorMap[node.id]) return;
                    indexColorMap[node.id] = deriveGroupColor(
                        indexColorMap[parentId],
                        index,
                        children.length,
                        dark,
                        bgHex
                    );
                    progressed = true;
                });
            });
            unresolved = unresolved.filter(function(node) {
                return !indexColorMap[node.id];
            });
            if (!progressed) break;
            guard++;
        }

        if (unresolved.length) {
            var fallbackParent = (rootNode && indexColorMap[rootNode.id]) || topPalette[0];
            unresolved.forEach(function(node, index) {
                indexColorMap[node.id] = deriveGroupColor(fallbackParent, index, unresolved.length, dark, bgHex);
            });
        }

        var nodeByUrl = {};
        nodes.forEach(function(node) {
            nodeByUrl[node.url] = node;
        });
        nodes.forEach(function(node) {
            if (indexColorMap[node.id]) {
                nodeColorMap[node.id] = indexColorMap[node.id];
                return;
            }
            var colors = [];
            var targets = node._indexTargets || [];
            targets.forEach(function(target) {
                if (indexColorMap[target.id]) colors.push(indexColorMap[target.id]);
            });
            if (colors.length) {
                nodeColorMap[node.id] = averageHexColors(colors);
                return;
            }
            var ancestor = findLowestAncestorIndexNode(node, nodeByUrl);
            var ancestorColor =
                (ancestor && indexColorMap[ancestor.id]) || (rootNode && indexColorMap[rootNode.id]) || topPalette[0];
            var steps = Math.max(1, (node._layoutDepth || 0) - ((ancestor && ancestor._layoutDepth) || 0));
            nodeColorMap[node.id] = deriveColorFromAncestor(ancestorColor, steps, dark, bgHex);
        });
    }

    function nodeColor(node) {
        return nodeColorMap[node.id] || "#2f6b3f";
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

    function radiusForWeight(weight) {
        return 3.5 + Math.sqrt(Math.max(0, weight)) * 0.5;
    }

    function uniqueGroups() {
        var seen = {};
        nodes.forEach(function(node) {
            if (node.group) seen[node.group] = true;
        });
        return Object.keys(seen).sort();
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
        indexNodes.forEach(function(indexNode) {
            if (!isLegendIndexNode(indexNode)) return;
            var item = makeElement("span", "legend-item");
            var swatch = makeElement("span", "legend-swatch");
            swatch.style.background = indexColorMap[indexNode.id] || "#2f6b3f";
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

    function buildNodeDepths() {
        rootNode = null;
        for (var i = 0; i < nodes.length; i++) {
            if (nodes[i].url === "/" || nodes[i].id === "root") {
                rootNode = nodes[i];
                break;
            }
        }
        if (!rootNode && nodes.length) rootNode = nodes[0];

        indexChildren = {};
        linkGroups.forEach(function(group) {
            if (group.types.indexOf("indexes") === -1) return;
            var parent = group.target;
            if (!indexChildren[parent.index]) indexChildren[parent.index] = [];
            indexChildren[parent.index].push(group.source);
        });

        var adjacency = {};
        linkGroups.forEach(function(group) {
            var sourceIndex = group.source.index;
            var targetIndex = group.target.index;
            if (!adjacency[sourceIndex]) adjacency[sourceIndex] = [];
            adjacency[sourceIndex].push(group.target);
            if (!adjacency[targetIndex]) adjacency[targetIndex] = [];
            adjacency[targetIndex].push(group.source);
        });

        nodes.forEach(function(node) {
            node._layoutDepth = -1;
        });
        if (rootNode) {
            rootNode._layoutDepth = 0;
            var queue = [rootNode];
            var head = 0;
            while (head < queue.length) {
                var current = queue[head++];
                var neighbors = adjacency[current.index] || [];
                for (var c = 0; c < neighbors.length; c++) {
                    var neighbor = neighbors[c];
                    if (neighbor._layoutDepth >= 0) continue;
                    neighbor._layoutDepth = current._layoutDepth + 1;
                    queue.push(neighbor);
                }
            }
        }
        nodes.forEach(function(node) {
            if (node._layoutDepth < 0) node._layoutDepth = 1;
        });
    }

    function computeDescendantCounts() {
        nodes.forEach(function(node) {
            var visited = {};
            visited[node.index] = true;
            var queue = [];
            var directChildren = indexChildren[node.index] || [];
            for (var i = 0; i < directChildren.length; i++) {
                var direct = directChildren[i];
                if (visited[direct.index]) continue;
                visited[direct.index] = true;
                queue.push(direct);
            }
            var count = 0;
            var head = 0;
            while (head < queue.length) {
                var current = queue[head++];
                count++;
                var children = indexChildren[current.index] || [];
                for (var c = 0; c < children.length; c++) {
                    var child = children[c];
                    if (visited[child.index]) continue;
                    visited[child.index] = true;
                    queue.push(child);
                }
            }
            node.descendantCount = count;
        });
    }

    function computeRadialTargets() {
        var counts = {};
        var maxDepth = 0;
        nodes.forEach(function(node) {
            counts[node._layoutDepth] = (counts[node._layoutDepth] || 0) + 1;
            if (node._layoutDepth > maxDepth) maxDepth = node._layoutDepth;
        });

        var radii = {};
        var cumulative = 0;
        var previous = 0;
        for (var depth = 0; depth <= maxDepth; depth++) {
            cumulative += counts[depth] || 0;
            if (depth === 0) {
                radii[depth] = 0;
            } else {
                radii[depth] = Math.max(previous + 110, Math.sqrt(cumulative) * 52 + depth * 18);
            }
            previous = radii[depth];
        }

        nodes.forEach(function(node) {
            node._targetRadius = node === rootNode ? 0 : radii[node._layoutDepth] || 0;
        });
    }

    function placeInitialRadial() {
        if (rootNode) {
            rootNode.x = 0;
            rootNode.y = 0;
            rootNode.vx = 0;
            rootNode.vy = 0;
        }
        var byDepth = {};
        nodes.forEach(function(node) {
            if (node === rootNode) return;
            if (!byDepth[node._layoutDepth]) byDepth[node._layoutDepth] = [];
            byDepth[node._layoutDepth].push(node);
        });
        Object.keys(byDepth).forEach(function(depthKey) {
            var depth = Number(depthKey);
            var layer = byDepth[depthKey];
            layer.forEach(function(node, index) {
                var angle = depth * 0.37 + (index * 2 * Math.PI) / layer.length;
                var radius = node._targetRadius || 0;
                node.x = Math.cos(angle) * radius;
                node.y = Math.sin(angle) * radius;
                node.vx = 0;
                node.vy = 0;
            });
        });
    }

    function fitView() {
        if (!nodes.length) return;
        var width = canvasRect.width;
        var height = canvasRect.height;
        if (!width || !height) return;

        if (rootNode) {
            rootNode.x = 0;
            rootNode.y = 0;
            rootNode.vx = 0;
            rootNode.vy = 0;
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

    function simulate(iterations) {
        var n = nodes.length;
        var linkDistance = 55;
        var repulsion = 9000;
        var linkStrength = 0.005;
        var radialStrength = 0.02;
        var gravity = 0.001;
        var damping = 0.82;
        var minForceDist2 = 36;
        var maxVelocity = 30;

        for (var iter = 0; iter < iterations; iter++) {
            var alpha = Math.max(0.02, 1 - iter / iterations);

            for (var i = 0; i < n; i++) {
                var a = nodes[i];
                for (var j = i + 1; j < n; j++) {
                    var b = nodes[j];
                    var dx = b.x - a.x;
                    var dy = b.y - a.y;
                    var dist2 = dx * dx + dy * dy;
                    if (dist2 < 0.01) {
                        dx = Math.random() - 0.5;
                        dy = Math.random() - 0.5;
                        dist2 = dx * dx + dy * dy + 0.01;
                    }
                    var effectiveDist2 = Math.max(dist2, minForceDist2);
                    var force = repulsion / (effectiveDist2 * Math.sqrt(effectiveDist2)) * alpha;
                    var fx = dx * force;
                    var fy = dy * force;
                    a.vx -= fx;
                    a.vy -= fy;
                    b.vx += fx;
                    b.vy += fy;
                }
            }

            for (var k = 0; k < linkGroups.length; k++) {
                var group = linkGroups[k];
                var source = group.source;
                var target = group.target;
                var ldx = target.x - source.x;
                var ldy = target.y - source.y;
                var dist = Math.sqrt(ldx * ldx + ldy * ldy) || 0.01;
                var lf = (dist - linkDistance) * linkStrength * alpha;
                var lfx = ldx / dist * lf;
                var lfy = ldy / dist * lf;
                source.vx += lfx;
                source.vy += lfy;
                target.vx -= lfx;
                target.vy -= lfy;
            }

            for (var m = 0; m < n; m++) {
                var node = nodes[m];
                if (node === rootNode) {
                    node.x = 0;
                    node.y = 0;
                    node.vx = 0;
                    node.vy = 0;
                    continue;
                }
                var targetRadius = node._targetRadius || 0;
                var currentRadius = Math.sqrt(node.x * node.x + node.y * node.y) || 0.01;
                if (targetRadius > 0) {
                    var radialForce = (targetRadius - currentRadius) * radialStrength * alpha;
                    node.vx += (node.x / currentRadius) * radialForce;
                    node.vy += (node.y / currentRadius) * radialForce;
                }
                node.vx -= node.x * gravity * alpha;
                node.vy -= node.y * gravity * alpha;
                node.vx *= damping;
                node.vy *= damping;
                var speed = Math.sqrt(node.vx * node.vx + node.vy * node.vy);
                if (speed > maxVelocity) {
                    node.vx *= maxVelocity / speed;
                    node.vy *= maxVelocity / speed;
                }
                node.x += node.vx;
                node.y += node.vy;
            }
        }
    }

    function drawArrow(x, y, angle, length, color) {
        var spread = 0.45;
        ctx.fillStyle = color;
        ctx.beginPath();
        ctx.moveTo(x, y);
        ctx.lineTo(x - length * Math.cos(angle - spread), y - length * Math.sin(angle - spread));
        ctx.lineTo(x - length * Math.cos(angle + spread), y - length * Math.sin(angle + spread));
        ctx.closePath();
        ctx.fill();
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
        nodes.forEach(function(node) {
            var rx = node.x * cos - node.y * sin;
            var ry = node.x * sin + node.y * cos;
            node._sx = rx * view.scale + view.x;
            node._sy = ry * view.scale + view.y;
            node._radius = radiusForWeight(node.degree + (node.descendantCount || 0));
        });

        var active = hovered || (interaction && interaction.mode === "node" ? interaction.node : null);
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

        if (!active && !filterActive) {
            var lineBatches = {};
            var arrowBatches = {};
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
                var count = group.types.length;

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

                    var lines = lineBatches[type];
                    if (!lines) lines = lineBatches[type] = [];
                    lines.push(startX, startY, endX, endY);

                    if (style.arrowTarget) {
                        var targetArrows = arrowBatches[type];
                        if (!targetArrows) targetArrows = arrowBatches[type] = [];
                        var targetAngle = Math.atan2(uy, ux);
                        targetArrows.push(
                            targetTipX,
                            targetTipY,
                            targetTipX - arrowLength * Math.cos(targetAngle - 0.45),
                            targetTipY - arrowLength * Math.sin(targetAngle - 0.45),
                            targetTipX - arrowLength * Math.cos(targetAngle + 0.45),
                            targetTipY - arrowLength * Math.sin(targetAngle + 0.45)
                        );
                    }
                    if (style.arrowSource) {
                        var sourceArrows = arrowBatches[type];
                        if (!sourceArrows) sourceArrows = arrowBatches[type] = [];
                        var sourceAngle = Math.atan2(-uy, -ux);
                        sourceArrows.push(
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

            Object.keys(lineBatches).forEach(function(type) {
                var style = EDGE_STYLES[type];
                var color = edgeColors[type];
                ctx.globalAlpha = 0.3;
                ctx.strokeStyle = color;
                ctx.fillStyle = color;
                ctx.lineWidth = 1.1;
                ctx.setLineDash(style.dashed ? [5, 3] : []);
                ctx.beginPath();
                var lines = lineBatches[type];
                for (var i = 0; i < lines.length; i += 4) {
                    ctx.moveTo(lines[i], lines[i + 1]);
                    ctx.lineTo(lines[i + 2], lines[i + 3]);
                }
                ctx.stroke();
                ctx.setLineDash([]);

                var arrows = arrowBatches[type];
                if (arrows && arrows.length) {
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
        } else {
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

                group.types.forEach(function(type, index) {
                    var style = EDGE_STYLES[type];
                    if (!style) return;
                    var color = edgeColors[type];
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
                    ctx.globalAlpha = alpha;
                    ctx.strokeStyle = color;
                    ctx.fillStyle = color;
                    ctx.lineWidth = lineWidth;
                    ctx.setLineDash(style.dashed ? [5, 3] : []);
                    ctx.beginPath();
                    ctx.moveTo(startX, startY);
                    ctx.lineTo(endX, endY);
                    ctx.stroke();
                    ctx.setLineDash([]);

                    if (style.arrowTarget) drawArrow(targetTipX, targetTipY, Math.atan2(uy, ux), arrowLength, color);
                    if (style.arrowSource) drawArrow(sourceTipX, sourceTipY, Math.atan2(-uy, -ux), arrowLength, color);
                });
            });
        }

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
                index: index,
                degree: 0,
                x: 0,
                y: 0,
                vx: 0,
                vy: 0
            };
        });

        var byId = {};
        nodes.forEach(function(node) {
            byId[node.id] = node;
        });

        var groupsByPair = {};
        linkGroups = [];
        (data.links || []).forEach(function(link) {
            var source = byId[link.source];
            var target = byId[link.target];
            if (!source || !target || !EDGE_STYLES[link.type]) return;
            var key = link.source + "\n" + link.target;
            var group = groupsByPair[key];
            if (!group) {
                group = { source: source, target: target, types: [] };
                groupsByPair[key] = group;
                linkGroups.push(group);
            }
            if (group.types.indexOf(link.type) === -1) group.types.push(link.type);
        });

        var neighborSets = nodes.map(function() {
            return {};
        });
        nodes.forEach(function(node) {
            node._indexTargets = [];
            node._categories = [];
            node._isIndexTarget = false;
        });
        linkGroups.forEach(function(group) {
            var source = group.source;
            var target = group.target;
            if (group.types.indexOf("indexes") !== -1) {
                source._indexTargets.push(target);
                target._isIndexTarget = true;
            }
            if (group.types.indexOf("categories") !== -1) {
                source._categories.push(target.id);
            }
            if (!neighborSets[source.index][target.index]) {
                neighborSets[source.index][target.index] = true;
                source.degree++;
            }
            if (!neighborSets[target.index][source.index]) {
                neighborSets[target.index][source.index] = true;
                target.degree++;
            }
        });

        buildNodeDepths();
        computeDescendantCounts();
        computeRadialTargets();
        placeInitialRadial();

        simulate(300);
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
        if (Math.abs(dx) + Math.abs(dy) > 3) interaction.moved = true;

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
            if (node.url) window.location.href = node.url;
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
            if (finished.node.url) window.location.href = finished.node.url;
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
