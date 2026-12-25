const statusText = document.querySelector("#status");
const timeRange = document.querySelector("#hours");
const timeLabel = new Intl.DateTimeFormat(undefined, { hour: "2-digit", minute: "2-digit" });
const lastReadingLabel = new Intl.DateTimeFormat(undefined, {
    dateStyle: "medium",
    timeStyle: "short",
});
const charts = [
    { id: "co2", fields: ["co2_ppm"], unit: " ppm", decimals: 0, minSpan: 100 },
    {
        id: "temperature",
        fields: ["sht_temperature_c", "scd_temperature_c"],
        unit: " °C",
        decimals: 1,
        minSpan: 2,
    },
    {
        id: "humidity",
        fields: ["sht_humidity_pct", "scd_humidity_pct"],
        unit: "%",
        decimals: 1,
        minSpan: 5,
    },
    {
        id: "particles",
        fields: ["pm2_5_ug_m3", "pm10_ug_m3"],
        unit: " µg/m³",
        decimals: 0,
        minSpan: 12,
        floor: 0,
    },
];

let chartData = null;
let refreshTimer;
let activeRequest;

function drawChart(chart, data) {
    const card = document.getElementById(chart.id);
    const canvas = card.querySelector("canvas");
    const { width, height } = canvas.getBoundingClientRect();
    const scale = window.devicePixelRatio || 1;
    canvas.width = Math.round(width * scale);
    canvas.height = Math.round(height * scale);
    const context = canvas.getContext("2d");
    context.scale(scale, scale);
    context.font = "11px system-ui, sans-serif";

    const latest = data.readings[data.readings.length - 1];
    // Show the main sensor, or the next one if it did not report this time.
    const headline = latest && chart.fields.map(field => latest[field]).find(Number.isFinite);
    card.querySelector(".reading").textContent = Number.isFinite(headline)
        ? headline.toFixed(chart.decimals) + chart.unit
        : "—";

    const values = data.readings.flatMap(reading =>
        chart.fields.map(field => reading[field]).filter(Number.isFinite)
    );
    if (!values.length) {
        context.fillStyle = "#455d53";
        context.textAlign = "center";
        context.fillText("No readings in this range", width / 2, height / 2);
        return;
    }

    const minimum = Math.min(...values);
    const maximum = Math.max(...values);
    const center = (minimum + maximum) / 2;
    const span = Math.max((maximum - minimum) * 1.15, chart.minSpan);
    const lowest = Math.max(center - span / 2, chart.floor ?? -Infinity);
    const left = 44;
    const right = width - 18;
    const top = 10;
    const bottom = height - 23;
    const x = time => left + (time - data.start) / (data.end - data.start) * (right - left);
    const y = value => bottom - (value - lowest) / span * (bottom - top);

    context.textBaseline = "middle";
    context.textAlign = "right";
    context.fillStyle = "#455d53";
    context.strokeStyle = "#dce6df";
    for (let tick = 0; tick <= 4; tick++) {
        const value = lowest + span * tick / 4;
        const line = y(value);
        context.fillText(value.toFixed(chart.decimals), left - 6, line);
        context.beginPath();
        context.moveTo(left, line);
        context.lineTo(right, line);
        context.stroke();
    }

    for (let tick = 0; tick <= 2; tick++) {
        const time = data.start + (data.end - data.start) * tick / 2;
        context.textAlign = ["left", "center", "right"][tick];
        context.fillText(timeLabel.format(time * 1000), x(time), height - 10);
    }

    chart.fields.forEach((field, index) => {
        context.strokeStyle = index === 0 ? "#08795b" : "#634fa2";
        context.fillStyle = context.strokeStyle;
        context.lineWidth = 2;
        context.setLineDash(index === 0 ? [] : [5, 4]);
        const points = [];
        let lastTime = null;
        context.beginPath();
        for (const reading of data.readings) {
            const value = reading[field];
            if (!Number.isFinite(value)) {
                lastTime = null;
                continue;
            }
            const time = reading.received_at;
            if (lastTime === null || time - lastTime > 90) {
                context.moveTo(x(time), y(value));
                points.push([x(time), y(value)]);
            } else {
                context.lineTo(x(time), y(value));
            }
            lastTime = time;
        }
        context.stroke();
        for (const [px, py] of points) {
            context.beginPath();
            context.arc(px, py, 2, 0, 2 * Math.PI);
            context.fill();
        }
    });
}

function drawCharts() {
    if (chartData) charts.forEach(chart => drawChart(chart, chartData));
}

async function refresh() {
    clearTimeout(refreshTimer);
    activeRequest?.abort();
    const controller = new AbortController();
    activeRequest = controller;
    try {
        const response = await fetch(`/api/readings?hours=${timeRange.value}`, {
            signal: controller.signal,
        });
        if (!response.ok) throw new Error(response.status);
        const data = await response.json();
        if (controller.signal.aborted) return;
        chartData = data;
        drawCharts();
        const latest = data.readings[data.readings.length - 1];
        statusText.textContent = latest
            ? `Last received ${lastReadingLabel.format(latest.received_at * 1000)}`
            : "No readings received in this time range.";
    } catch (error) {
        if (controller.signal.aborted) return;
        statusText.textContent = "Could not load readings. Retrying shortly.";
    } finally {
        if (!controller.signal.aborted) refreshTimer = setTimeout(refresh, 30000);
    }
}

timeRange.addEventListener("change", refresh);
window.addEventListener("resize", drawCharts);
refresh();
