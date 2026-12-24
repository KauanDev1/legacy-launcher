// SPDX-License-Identifier: MIT
#include "runtime/lan_play.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <set>
#include <utility>

#include "runtime/kernel/online.h"

namespace lr::runtime {

using lr::kernel::kMostPlayers;
using lr::kernel::Online;
using lr::net::Entry;

LanPlay::LanPlay(Online& online, Ask ask) : online_(online), ask_(std::move(ask)), thread_([this] { run(); }) {}

LanPlay::~LanPlay() {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    stop_ = true;
  }
  added_.notify_all();
  thread_.join();
}

void LanPlay::add(Task task) {
  std::lock_guard<std::mutex> lock(mutex_);
  tasks_.push_back(std::move(task));
  added_.notify_all();
}

void LanPlay::run() {
  for (;;) {
    Task task;
    {
      std::unique_lock<std::mutex> lock(mutex_);
      added_.wait(lock, [&] { return stop_ || !tasks_.empty(); });
      if (stop_) return;
      task = std::move(tasks_.front());
      tasks_.pop_front();
    }
    task();
  }
}

std::optional<uint32_t> LanPlay::ask(std::string title, std::string text, std::vector<std::string> buttons, uint32_t seconds) {
  std::fprintf(stderr, "[lan] asks: %s | %s\n", title.c_str(), text.c_str());
  lr::kernel::MessageBox box{std::move(title), std::move(text), std::move(buttons), 0};
  box.ours = true;
  box.seconds = seconds;
  return ask_(box);
}

void LanPlay::show_players() {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (std::exchange(listing_, true)) return;
  }
  add([this] {
    players();
    std::lock_guard<std::mutex> lock(mutex_);
    listing_ = false;
  });
}

void LanPlay::invited(const lr::net::Invitation& v) {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!inviting_.emplace(v.from, true).second) return;  // the same one, insisting
  }
  add([this, v, came = std::chrono::steady_clock::now()] {
    // Another box may have been open for long; who invited is not waiting any more.
    if (std::chrono::steady_clock::now() - came < std::chrono::seconds(kSeconds)) invitation(v);
    else online_.lan().answer(v, false);
    std::lock_guard<std::mutex> lock(mutex_);
    inviting_.erase(v.from);
  });
}

void LanPlay::answered(const lr::net::Peer& who, bool accepted) {
  add([this, who, accepted] {
    if (!accepted) ask("Convite", who.nick + " não quis entrar agora.", {"OK"}, 10);
  });
}

void LanPlay::players() {
  constexpr size_t kPage = 6;
  size_t first = 0;
  std::set<uint64_t> invited;
  std::string said;  // about the last choice, above the list
  for (;;) {
    const auto world = online_.world();
    if (!world) {
      ask("Jogar em rede", "Para convidar alguém, entre em um mundo com a opção \"Jogo online\" ligada.", {"OK"});
      return;
    }
    if (online_.players() >= kMostPlayers) {
      ask("Jogar em rede", "O mundo está cheio: cabem " + std::to_string(kMostPlayers) + " jogadores.", {"OK"});
      return;
    }
    std::vector<lr::net::Peer> peers = online_.lan().peers();
    std::erase_if(peers, [&](const auto& p) { return p.id == world->owner || online_.inside(p.nick); });
    if (first >= peers.size()) first = 0;
    std::vector<std::string> buttons;
    const size_t count = std::min(kPage, peers.size() - first);
    for (size_t i = 0; i < count; ++i) {
      const lr::net::Peer& p = peers[first + i];
      buttons.push_back(p.nick + (invited.contains(p.id) ? " (convidado)" : p.playing ? " (em outro mundo)" : ""));
    }
    const bool more = peers.size() > kPage;
    if (more) buttons.emplace_back("Mais jogadores");
    buttons.emplace_back(peers.empty() ? "Procurar de novo" : "Atualizar a lista");
    buttons.emplace_back("Fechar");
    const auto pressed = ask("Convidar para o mundo",
                             said + (peers.empty() ? "Ninguém mais com o jogo aberto nesta rede."
                                                   : "Quem está com o jogo aberto nesta rede. Escolha quem convidar."),
                             buttons);
    said.clear();
    if (!pressed || *pressed + 1 >= buttons.size()) return;
    if (*pressed >= count) {
      if (more && *pressed == count) first += kPage;
      continue;
    }
    const lr::net::Peer& who = peers[first + *pressed];
    if (online_.lan().invite(who.id, *world)) {
      invited.insert(who.id);
      said = "Convite enviado para " + who.nick + ". ";
    } else {
      said = who.nick + " não está mais na rede. ";
    }
  }
}

void LanPlay::invitation(const lr::net::Invitation& v) {
  const bool own = v.owner == v.from;
  const std::string where = own ? "jogar no mesmo mundo" : "o mundo de " + v.owner_nick;
  const auto accept = ask("Convite de " + v.nick, v.nick + " te convidou para " + where + ".", {"Aceitar", "Recusar"}, kSeconds);
  if (accept != 0u) {
    online_.lan().answer(v, false);
    return;
  }
  const bool playing = online_.world().has_value();
  const auto now = ask("Entrar agora?",
                       "Deseja entrar no mundo de " + v.owner_nick + " agora?" + (playing ? " Você vai sair do mundo em que está." : ""),
                       {"Entrar", "Agora não"}, kSeconds);
  online_.lan().answer(v, now == 0u);
  if (now != 0u) return;
  switch (online_.enter(v)) {
    case Entry::Welcome: return;
    case Entry::Full: ask("Mundo cheio", "O mundo de " + v.owner_nick + " já tem " + std::to_string(kMostPlayers) + " jogadores.", {"OK"}); return;
    case Entry::NickInUse:
      ask("Nick em uso", "Já existe um " + online_.lan().nick() + " nesse mundo. Troque o seu nick no launcher e tente de novo.", {"OK"});
      return;
    case Entry::Closed: ask("Mundo fechado", v.owner_nick + " não está mais nesse mundo.", {"OK"}); return;
    case Entry::NoAnswer: ask("Sem resposta", "O jogo de " + v.owner_nick + " não respondeu.", {"OK"}); return;
  }
}

}  // namespace lr::runtime
