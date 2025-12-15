#!/usr/bin/env node

/**
 * UDP Broadcast Bridge Server
 * Receives UDP broadcasts from ESP32 and forwards them to web clients via WebSocket
 */

const dgram = require('dgram');
const WebSocket = require('ws');

const UDP_SENSOR_PORT = 12345;  // Sensor data port
const UDP_LOG_PORT = 13131;     // Log data port
const WS_PORT = 8080;

// Create UDP sockets
const udpSensorSocket = dgram.createSocket('udp4');
const udpLogSocket = dgram.createSocket('udp4');

// Create WebSocket server
const wss = new WebSocket.Server({ port: WS_PORT });

let connectedClients = new Set();
let latestSensorData = null;
let esp32IP = null;

// WebSocket server handlers
wss.on('connection', (ws) => {
    console.log('✅ New WebSocket client connected');
    connectedClients.add(ws);
    
    // Send latest sensor data immediately if available
    if (latestSensorData) {
        ws.send(JSON.stringify({ type: 'sensor', data: latestSensorData }));
    }
    
    ws.on('close', () => {
        console.log('❌ WebSocket client disconnected');
        connectedClients.delete(ws);
    });
    
    ws.on('error', (error) => {
        console.error('WebSocket error:', error);
        connectedClients.delete(ws);
    });
});

// UDP Sensor Socket handlers
udpSensorSocket.on('error', (err) => {
    console.error('UDP sensor socket error:', err);
    udpSensorSocket.close();
});

udpSensorSocket.on('message', (msg, rinfo) => {
    try {
        const data = JSON.parse(msg.toString());
        data.timestamp = new Date().toISOString();
        data.esp32_ip = rinfo.address;
        
        // Store ESP32 IP for camera access
        if (data.ip) {
            esp32IP = data.ip;
        } else {
            esp32IP = rinfo.address;
        }
        
        latestSensorData = data;
        
        console.log(`📡 Sensor from ${rinfo.address}:${rinfo.port} - Distance: ${data.distance}m`);
        
        // Broadcast to all connected WebSocket clients
        const message = JSON.stringify({ type: 'sensor', data: data });
        connectedClients.forEach((client) => {
            if (client.readyState === WebSocket.OPEN) {
                client.send(message);
            }
        });
    } catch (error) {
        console.error('Error parsing sensor UDP message:', error);
    }
});

udpSensorSocket.on('listening', () => {
    const address = udpSensorSocket.address();
    console.log('🎯 UDP Bridge Server Started');
    console.log(`📡 Listening for sensor data on port ${address.port}`);
});

// UDP Log Socket handlers
udpLogSocket.on('error', (err) => {
    console.error('UDP log socket error:', err);
    udpLogSocket.close();
});

udpLogSocket.on('message', (msg, rinfo) => {
    try {
        const logText = msg.toString();
        const logData = {
            timestamp: new Date().toISOString(),
            message: logText,
            source: rinfo.address
        };
        
        console.log(`📝 Log from ${rinfo.address}: ${logText.substring(0, 50)}...`);
        
        // Broadcast to all connected WebSocket clients
        const message = JSON.stringify({ type: 'log', data: logData });
        connectedClients.forEach((client) => {
            if (client.readyState === WebSocket.OPEN) {
                client.send(message);
            }
        });
    } catch (error) {
        console.error('Error processing log message:', error);
    }
});

udpLogSocket.on('listening', () => {
    const address = udpLogSocket.address();
    console.log(`📝 Listening for logs on port ${address.port}`);
    console.log(`🌐 WebSocket server running on ws://localhost:${WS_PORT}`);
    console.log('Waiting for ESP32 broadcasts...\n');
});

// Bind UDP sockets to listen for broadcasts
udpSensorSocket.bind(UDP_SENSOR_PORT, () => {
    udpSensorSocket.setBroadcast(true);
});

udpLogSocket.bind(UDP_LOG_PORT, () => {
    udpLogSocket.setBroadcast(true);
});

// Handle graceful shutdown
process.on('SIGINT', () => {
    console.log('\n🛑 Shutting down...');
    udpSensorSocket.close();
    udpLogSocket.close();
    wss.close();
    process.exit(0);
});
