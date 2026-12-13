# AI Player — Geometry Dash (Geode)

A lightweight, local AI-player mod for Geometry Dash on Android.

## Project status

**Planning / implementation not yet complete.** This repository contains the project specification; no installable `.geode` package is available yet.

## Gameplay modes

The mod will provide two mutually exclusive modes:

- **Play With Me** — an AI companion that plays alongside the user.
- **Play For Me** — an AI that controls the user's character.

Both modes are intended to support official and custom levels.

## AI system

- Up to 10 independent AI agents, including a Primary agent.
- Each agent keeps its own identity, neural parameters, memory, experience, death history, and playing style.
- Agents may observe the player and other agents. Observation may update the observer, but agents never copy another agent's neural parameters or memory.
- Learning sources: the agent's own attempts and outcomes, observation of the player, and observation of other agents.
- A shared initial ruleset will describe Geometry Dash mechanics; individual experience and style remain independent.

## Neural visualization

During gameplay, a compact overlay in the lower-left corner will display actual neural activity, connections, and decisions from the active agent. It must not be a decorative or fabricated animation.

## Persistence

Agent data will be stored locally in separate per-agent directories, with a manager file for the agent roster. The exact storage format will be selected during implementation.

## Initial development target

The first playable milestone is **Stereo Madness**. Later milestones will expand level coverage without discarding previously learned agent data.

## Constraints

- Android / ARM64 first.
- Lightweight enough for modest mobile hardware.
- Local operation; no remote inference server required.
- Built with the Geode SDK and packaged as a `.geode` mod.

## Architecture decision still open

The neural architecture (for example, a plastic neural network, spiking neural network, or neuroevolution-based design) has not yet been selected. It will be chosen before implementing the agent core, rather than silently assuming one.
