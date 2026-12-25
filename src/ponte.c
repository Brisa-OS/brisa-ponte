/*
 * ponte 1.0 (29/11): conexões com outros computadores, para toque. Substitui os apps "Cliente SSH" e
 * "Área remota" (pedido do Alan na revisão dos apps).
 * - Lista de servidores salvos (/mnt/sd/ponte.conf, permissão 600; a senha é opcional e fica gravada por
 *   decisão do Alan; vazia = o terminal/servidor pergunta).
 * - SSH: "Terminal" abre o xterm já conectado (dbclient do sistema); "Arquivos" monta o servidor por SFTP
 *   (sshfs, ponte-sftp) em /mnt/remoto/<nome> e abre no Arquivos (lugar "Remoto"), como um WinSCP.
 * - RDP: fecha o teclado (ele cobria metade da tela e o rdesktop ficava cortado) e abre em tela cheia.
 * - Formulário nativo: um campo por vez, no alto, acima do teclado virtual (como a VPN); olho na senha;
 *   toque longo nos campos (Copiar/Colar/Selecionar tudo).
 * 1.1 (15/12): textos traduzíveis (idioma.h; docs/19-idiomas.md).
 * 1.2 (24/12, F6b): texto responsivo (EST_TEXTO_RESPONSIVO: abrevia/"…" em vez de encolher); lista em retrato com os
 *     botões numa 2ª fileira do cartão; rótulos do formulário crescem com a fonte. Prévia sem X: PONTE_PNG/_W/_H/_TELA
 *     (lista | form | foco) com PONTE_CONF (outro arquivo de servidores; o /mnt/sd/ponte.conf não é lido nem gravado).
 */
#include <X11/Xlib.h>
#include <X11/keysym.h>
#include <cairo/cairo-xlib.h>
#include <sys/stat.h>
#include "estacao.h"
#include "idioma.h"

#define CONF_PADRAO "/mnt/sd/ponte.conf"
static const char *CONF = CONF_PADRAO;   /* PONTE_CONF (prévia/teste) troca o arquivo */
#define MAXS 32
enum { NOME, HOST, PORTA, USU, SENHA, NCAMPOS };
static const char *ROT[NCAMPOS] = {N_("Nome"), N_("Servidor"), N_("Porta"), N_("Usuário"), N_("Senha")};
static const char *DICA[NCAMPOS] = {N_("ex.: servidor do homelab"), N_("nome ou IP (ex.: 192.168.0.20)"), "", N_("seu usuário no servidor"), N_("opcional: vazio = perguntar ao conectar")};
typedef struct { int rdp; char v[NCAMPOS][128]; } Serv;
static Serv sv[MAXS]; static int ns;
static Serv ed; static int ed_idx = -1, editando, foco = -1, confirma_excluir;   /* formulário */
static Display *d; static Window win; static int W = 800, H = 414, scr;
static cairo_surface_t *sup; static cairo_t *cr;
static char msg[200]; static int rolagem, rol_max;

/* ---- arquivo: tipo<TAB>nome<TAB>host<TAB>porta<TAB>usuário<TAB>senha ---- */
static void carrega(void) {
    ns = 0; FILE *f = fopen(CONF, "r"); char l[800];
    if (!f) return;
    while (fgets(l, sizeof l, f) && ns < MAXS) {
        l[strcspn(l, "\n")] = 0; if (!l[0] || l[0] == '#') continue;
        Serv *s = &sv[ns]; memset(s, 0, sizeof *s); char *p = l, *t; int k = -1;
        while (p && k < NCAMPOS) {
            t = strchr(p, '\t'); if (t) *t = 0;
            if (k < 0) s->rdp = !strcmp(p, "rdp"); else snprintf(s->v[k], 128, "%s", p);
            k++; p = t ? t + 1 : NULL;
        }
        if (s->v[HOST][0]) ns++;
    }
    fclose(f);
}
static void grava(void) {
    char tmp[300]; snprintf(tmp, sizeof tmp, "%s.novo", CONF);
    mode_t m = umask(077); FILE *f = fopen(tmp, "w"); umask(m); if (!f) { snprintf(msg, sizeof msg, _("Não consegui gravar %s"), CONF); return; }
    for (int i = 0; i < ns; i++) fprintf(f, "%s\t%s\t%s\t%s\t%s\t%s\n", sv[i].rdp ? "rdp" : "ssh", sv[i].v[NOME], sv[i].v[HOST], sv[i].v[PORTA], sv[i].v[USU], sv[i].v[SENHA]);
    fclose(f); chmod(tmp, 0600); rename(tmp, CONF); sync();
}

/* ---- ações ---- */
static void ambiente(Serv *s) {   /* os dados vão por variáveis de ambiente (sem montar comando com aspas) */
    char dest[300]; snprintf(dest, sizeof dest, "%s%s%s", s->v[USU], s->v[USU][0] ? "@" : "", s->v[HOST]);
    setenv("PONTE_NOME", s->v[NOME][0] ? s->v[NOME] : s->v[HOST], 1); setenv("PONTE_HOST", s->v[HOST], 1);
    setenv("PONTE_DEST", dest, 1); setenv("PONTE_USU", s->v[USU], 1);
    setenv("PONTE_PORTA", s->v[PORTA][0] ? s->v[PORTA] : (s->rdp ? "3389" : "22"), 1);
    if (s->v[SENHA][0]) setenv("PONTE_SENHA", s->v[SENHA], 1); else unsetenv("PONTE_SENHA");
}
static void limpa_ambiente(void) { unsetenv("PONTE_SENHA"); unsetenv("PONTE_DEST"); unsetenv("PONTE_USU"); unsetenv("PONTE_HOST"); unsetenv("PONTE_NOME"); unsetenv("PONTE_PORTA"); }
static void terminal(Serv *s) {
    ambiente(s);
    est_executa("com-teclado xterm -fa DejaVuSansMono -fs 11 -T \"Ponte: $PONTE_NOME\" -e sh -c '"
                "[ -n \"$PONTE_SENHA\" ] && export DROPBEAR_PASSWORD=\"$PONTE_SENHA\"; unset PONTE_SENHA; "
                "dbclient -y -p \"$PONTE_PORTA\" \"$PONTE_DEST\"; echo; echo \"Conexão encerrada. Toque no ✕ para fechar.\"; read x'");
    limpa_ambiente(); snprintf(msg, sizeof msg, _("Abrindo o terminal em %s..."), s->v[HOST]);
}
static void remoto(Serv *s) {
    ambiente(s);
    /* o teclado virtual cobria metade da tela e o rdesktop abria cortado (29/11): fecha antes */
    est_executa("teclado fechar; sleep 0.5; "
                "if [ -n \"$PONTE_SENHA\" ]; then printf '%s\\n' \"$PONTE_SENHA\" | rdesktop -f -a 16 -x l -u \"$PONTE_USU\" -p - \"$PONTE_HOST:$PONTE_PORTA\"; "
                "else rdesktop -f -a 16 -x l ${PONTE_USU:+-u \"$PONTE_USU\"} \"$PONTE_HOST:$PONTE_PORTA\"; fi > /tmp/ponte-rdp.log 2>&1");
    limpa_ambiente(); snprintf(msg, sizeof msg, _("Abrindo a área remota de %s (log: /tmp/ponte-rdp.log)"), s->v[HOST]);
}
static void arquivos_sftp(Serv *s) {
    ambiente(s);
    char r[200] = ""; FILE *p;
    struct sigaction sn = {0}, sa; sn.sa_handler = SIG_DFL; sigaction(SIGCHLD, &sn, &sa);
    snprintf(msg, sizeof msg, _("Conectando aos arquivos de %s..."), s->v[HOST]);
    if ((p = popen("ponte-sftp 2>&1 | tail -1", "r"))) { if (fgets(r, sizeof r, p)) r[strcspn(r, "\n")] = 0; pclose(p); }
    sigaction(SIGCHLD, &sa, NULL); limpa_ambiente();
    if (!strncmp(r, "OK ", 3)) { char c[300]; snprintf(c, sizeof c, "arquivos '%s'", r + 3); est_executa(c); snprintf(msg, sizeof msg, _("Arquivos de %s abertos no Arquivos (lugar Remoto)"), s->v[HOST]); }
    else snprintf(msg, sizeof msg, "%s", r[0] ? r : _("Não conectou"));
}

/* ---- desenho ---- */
static void campo(double x, double y, double w, double h, int i) {
    est_cor(cr, T.escuro ? "#0e151d" : "#eef3f8", 1); est_ret(cr, x, y, w, h, 8); cairo_fill(cr);
    if (foco == i) { est_cor(cr, T.destaque, 1); cairo_set_line_width(cr, 3); est_ret(cr, x + 1.5, y + 1.5, w - 3, h - 3, 8); cairo_stroke(cr); }
    char v[200];
    if (i == SENHA && !est_ver_senha) { v[0] = 0; for (size_t k = 0; k < strlen(ed.v[i]) && k < 40; k++) strcat(v, "•"); }
    else snprintf(v, sizeof v, "%s", ed.v[i]);
    if (i == PORTA && !v[0]) snprintf(v, sizeof v, "%s", ed.rdp ? "3389" : "22");
    if (!v[0]) { est_cor(cr, T.texto2, 0.7); est_texto(cr, DICA[i][0] ? _(DICA[i]) : "", x + 12, y + h / 2 + 6, 14, 0, 0, i == SENHA ? w - (est_tem_senhas() ? 2 : 1) * h - 14 : w - 60); }
    else {
        if (foco == i) est_mt_campo(cr, v, NULL, x + 12, y + h / 2 + 6, 16, i == SENHA ? w - 2 * h - 14 : w - 60, y + 8, h - 16);   /* seleção (Selecionar 2.1) */
        /* campo em edição: só encolhe, como antes ("…" no lugar do cursor confunde; o est_mt_campo usa o mesmo desenho) */
        int resp = EST_TEXTO_RESPONSIVO; if (foco == i) EST_TEXTO_RESPONSIVO = 0;
        est_cor(cr, T.texto, 1); double lw = est_texto(cr, v, x + 12, y + h / 2 + 6, 16, 0, 0, i == SENHA ? w - 2 * h - 14 : w - 60);
        EST_TEXTO_RESPONSIVO = resp;
        if (foco == i) { est_cor(cr, T.destaque, 1); cairo_rectangle(cr, x + 14 + lw, y + 10, 2, h - 20); cairo_fill(cr); }
    }
    zona(x, y, w, h, 100 + i);
    if (i == SENHA) { est_olho(cr, x + w - h, y + 4, h - 8); zona(x + w - h, y, h, h, 150); }
    if (i == SENHA && est_tem_senhas()) { est_chave(cr, x + w - 2 * h, y + 4, h - 8); zona(x + w - 2 * h, y, h, h, 151); }   /* 🔑 do Senhas */
}
static void desenha_form(void) {
    double m = 14;
    if (foco >= 0) {   /* um campo por vez, no alto (o teclado virtual ocupa a metade de baixo) */
        est_cor(cr, T.texto2, 1); est_texto(cr, _(ROT[foco]), m, 26, 14, 1, 0, W);
        campo(m, 36, W - 2 * m, 56, foco);
        double bw = (W - 3 * m) / 2;
        est_botao(cr, m, 104, bw, 50, foco < NCAMPOS - 1 ? _("Próximo") : _("Pronto"), T.destaque, 16); zona(m, 104, bw, 50, 160);
        est_botao(cr, 2 * m + bw, 104, bw, 50, _("Salvar"), T.ok, 16); zona(2 * m + bw, 104, bw, 50, 161);
        return;
    }
    double bw = W < 600 ? 90 : 110;   /* tipo (retrato: mais estreitos, o título cabe) */
    est_cor(cr, T.texto, 1); est_texto(cr, ed_idx >= 0 ? "Editar servidor" : "Novo servidor", m, 28, 16, 1, 0, W - 3 * m - 2 * bw - 8);
    est_botao(cr, W - m - 2 * bw - 8, 8, bw, 36, "SSH", !ed.rdp ? T.destaque : "#8a9bb0", 14); zona(W - m - 2 * bw - 8, 8, bw, 36, 170);
    est_botao(cr, W - m - bw, 8, bw, 36, "RDP", ed.rdp ? T.destaque : "#8a9bb0", 14); zona(W - m - bw, 8, bw, 36, 171);
    double y = 52, lw = EST_FONTE > 1 ? 100 * EST_FONTE : 100;   /* coluna dos rótulos cresce com o texto (F6b) */
    for (int i = 0; i < NCAMPOS; i++) {
        est_cor(cr, T.texto2, 1); est_texto(cr, _(ROT[i]), m, y + 28, 13, 1, 0, lw - 6);
        campo(m + lw, y, W - 2 * m - lw, 44, i); y += 52;
    }
    double b3 = (W - 4 * m) / 3;
    est_botao(cr, m, y + 4, b3, 50, _("Salvar"), T.ok, 15); zona(m, y + 4, b3, 50, 161);
    est_botao(cr, 2 * m + b3, y + 4, b3, 50, _("Cancelar"), "#8a9bb0", 15); zona(2 * m + b3, y + 4, b3, 50, 162);
    if (ed_idx >= 0) { est_botao(cr, 3 * m + 2 * b3, y + 4, b3, 50, confirma_excluir ? _("Confirmar exclusão") : _("Excluir"), T.perigo, 15); zona(3 * m + 2 * b3, y + 4, b3, 50, 163); }
}
static void desenha_lista(void) {
    int ret = W < 600;   /* retrato (F6b): botões numa 2ª fileira do cartão, o nome usa a largura toda */
    double m = 12, y0 = 8 - rolagem, ch = ret ? 132 : 74;
    for (int i = 0; i < ns; i++) {
        double y = y0 + i * (ch + 8); if (y > H - 70 || y + ch < 0) continue;
        Serv *s = &sv[i];
        est_cartao(cr, m, y, W - 2 * m, ch, 0);
        est_cor(cr, s->rdp ? "#c26a12" : "#2e7d32", 1); est_ret(cr, m + 12, y + 18, 54, 36, 8); cairo_fill(cr);
        est_cor(cr, "#ffffff", 1); est_texto(cr, s->rdp ? "RDP" : "SSH", m + 39, y + 42, 14, 1, 1, 50);
        double tw = ret ? W - 2 * m - 80 - 12 : W - 470;
        est_cor(cr, T.texto, 1); est_texto(cr, s->v[NOME][0] ? s->v[NOME] : s->v[HOST], m + 80, y + 30, 16, 1, 0, tw);
        char sub[300]; snprintf(sub, sizeof sub, "%s%s%s%s%s", s->v[USU], s->v[USU][0] ? "@" : "", s->v[HOST], s->v[PORTA][0] ? ":" : "", s->v[PORTA]);
        est_cor(cr, T.texto2, 1); est_texto(cr, sub, m + 80, y + 54, 12, 0, 0, tw);
        if (ret) {   /* 2ª fileira: [Terminal][Arquivos][⋮] ou [Conectar][⋮], alvos de 50 px */
            double by = y + 72, x1 = m + 12, xf = W - m - 12 - 52, g = 8;
            est_botao(cr, xf, by, 52, 50, "⋮", "#5b7894", 18); zona(xf, by, 52, 50, 3000 + i);
            if (s->rdp) { est_botao(cr, x1, by, xf - g - x1, 50, _("Conectar"), T.ok, 15); zona(x1, by, xf - g - x1, 50, 1000 + i); }
            else {
                double bw2 = (xf - g - x1 - g) / 2;
                est_botao(cr, x1, by, bw2, 50, _("Terminal"), T.ok, 14); zona(x1, by, bw2, 50, 1000 + i);
                est_botao(cr, x1 + bw2 + g, by, bw2, 50, _("Arquivos"), T.destaque, 14); zona(x1 + bw2 + g, by, bw2, 50, 2000 + i);
            }
            continue;
        }
        double bx = W - m - 12, bw = 116;
        bx -= 52; est_botao(cr, bx, y + 14, 46, 46, "⋮", "#5b7894", 18); zona(bx, y + 14, 46, 46, 3000 + i);
        if (s->rdp) { bx -= 2 * bw + 16; est_botao(cr, bx, y + 14, 2 * bw + 8, 46, _("Conectar"), T.ok, 15); zona(bx, y + 14, 2 * bw + 8, 46, 1000 + i); }
        else {
            bx -= bw + 8; est_botao(cr, bx, y + 14, bw, 46, _("Arquivos"), T.destaque, 14); zona(bx, y + 14, bw, 46, 2000 + i);
            bx -= bw + 8; est_botao(cr, bx, y + 14, bw, 46, _("Terminal"), T.ok, 14); zona(bx, y + 14, bw, 46, 1000 + i);
        }
    }
    if (!ns) { est_cor(cr, T.texto2, 1); est_texto(cr, _("Nenhum servidor salvo. Toque em \"Novo servidor\"."), W / 2.0, 90, 15, 0, 1, W - 40); }
    rol_max = ns * (ch + 8) - (H - 78); if (rol_max < 0) rol_max = 0;
    est_cor(cr, T.barra, 1); cairo_rectangle(cr, 0, H - 64, W, 64); cairo_fill(cr);
    double nb = W < 600 ? 190 : 230;   /* retrato: sobra espaço para a mensagem */
    est_botao(cr, 12, H - 56, nb, 48, _("+ Novo servidor"), T.destaque, 15); zona(12, H - 56, nb, 48, 10);
    if (msg[0]) { est_cor(cr, T.barra_txt, 1); est_texto(cr, msg, nb + 26, H - 26, 12, 0, 0, W - nb - 40); }
}
static void desenha(void) {
    if (idioma_confere() && d) est_janela_app(d, win, _("Ponte"), "ponte");   /* idioma trocado ao vivo */
    cairo_push_group(cr); zonas_limpa(); tema_carrega(); est_fundo(cr, W, H);
    if (editando) desenha_form(); else desenha_lista();
    est_mt_desenha(cr, W, H);
    cairo_pop_group_to_source(cr); cairo_paint(cr); cairo_surface_flush(sup); if (d) XFlush(d);
}

/* ---- toque ---- */
static void foca(int i) {
    if (i != SENHA) est_ver_senha = 0;
    foco = i; est_mt.tudo = 0;
    if (i >= 0) { est_foca(d, win); est_executa("teclado mostrar"); } else est_executa("teclado esconder");
}
static int valido(const char *s) { for (; *s; s++) if (*s == '\t' || *s == '\n') return 0; return 1; }
static void salvar(void) {
    for (int i = 0; i < NCAMPOS; i++) if (!valido(ed.v[i])) { snprintf(msg, sizeof msg, "%s", _("Campo com caractere inválido")); return; }
    if (!ed.v[HOST][0]) { snprintf(msg, sizeof msg, "%s", _("Preencha o servidor")); foca(HOST); return; }
    for (const char *p = ed.v[PORTA]; *p; p++) if (*p < '0' || *p > '9') { snprintf(msg, sizeof msg, "%s", _("Porta: só números")); foca(PORTA); return; }
    if (ed_idx >= 0) sv[ed_idx] = ed; else if (ns < MAXS) sv[ns++] = ed;
    grava(); foca(-1); editando = 0; memset(&ed, 0, sizeof ed); est_ver_senha = 0;
    snprintf(msg, sizeof msg, "%s", _("Servidor salvo"));
}
static void toque(int z) {
    if (est_mt.aberto) { if (foco >= 0) est_mt_toque(z, d, win, ed.v[foco], sizeof ed.v[0]); else est_mt.aberto = 0; return; }
    if (editando) {
        if (z == 150) { est_ver_senha = !est_ver_senha; return; }
        if (z == 151) { if (est_senha_do_cofre(d, win, ed.v[SENHA], sizeof ed.v[SENHA])) est_mt.tudo = 0; return; }
        if (z >= 100 && z < 100 + NCAMPOS) { foca(z - 100); return; }
        switch (z) {
        case 160: foca(foco < NCAMPOS - 1 ? foco + 1 : -1); break;
        case 161: salvar(); break;
        case 162: foca(-1); editando = 0; memset(&ed, 0, sizeof ed); est_ver_senha = 0; msg[0] = 0; break;
        case 163: if (!confirma_excluir) { confirma_excluir = 1; return; }
                  for (int i = ed_idx; i < ns - 1; i++) sv[i] = sv[i + 1];
                  ns--; grava(); editando = 0; memset(&ed, 0, sizeof ed); snprintf(msg, sizeof msg, "%s", _("Servidor excluído")); break;
        case 170: ed.rdp = 0; break;
        case 171: ed.rdp = 1; break;
        default: if (foco >= 0) foca(-1);
        }
        if (z != 163) confirma_excluir = 0;
        return;
    }
    if (z == 10) { memset(&ed, 0, sizeof ed); ed_idx = -1; editando = 1; confirma_excluir = 0; msg[0] = 0; foca(NOME); return; }
    if (z >= 3000 && z < 3000 + ns) { ed = sv[z - 3000]; ed_idx = z - 3000; editando = 1; confirma_excluir = 0; msg[0] = 0; return; }
    if (z >= 2000 && z < 2000 + ns) { arquivos_sftp(&sv[z - 2000]); return; }
    if (z >= 1000 && z < 1000 + ns) { if (sv[z - 1000].rdp) remoto(&sv[z - 1000]); else terminal(&sv[z - 1000]); }
}
int main(void) {
    EST_TEXTO_RESPONSIVO = 1;   /* F6b (24/12): rótulos com limite abreviam / "…" em vez de encolher sem fim */
    if (getenv("PONTE_CONF") && *getenv("PONTE_CONF")) CONF = getenv("PONTE_CONF");
    if (getenv("PONTE_PNG")) {   /* prévia sem X (F6b): PONTE_TELA = lista | form | foco */
        tema_carrega(); idioma_inicia("ponte");
        if (getenv("PONTE_W")) W = atoi(getenv("PONTE_W"));
        if (getenv("PONTE_H")) H = atoi(getenv("PONTE_H"));
        const char *t = getenv("PONTE_TELA"); t = t ? t : "lista";
        carrega();
        if (strcmp(t, "lista")) {   /* formulário com o 1º servidor (o de nome comprido) */
            if (ns) { ed = sv[0]; ed_idx = 0; } else ed_idx = -1;
            editando = 1; if (!strcmp(t, "foco")) foco = HOST;
        } else snprintf(msg, sizeof msg, _("Abrindo a área remota de %s (log: /tmp/ponte-rdp.log)"), ns ? sv[ns - 1].v[HOST] : "?");
        sup = cairo_image_surface_create(CAIRO_FORMAT_RGB24, W, H); cr = cairo_create(sup);
        desenha(); cairo_surface_write_to_png(sup, getenv("PONTE_PNG")); return 0;
    }
    if (!(d = XOpenDisplay(NULL))) return 1;
    tema_carrega();   /* antes de qualquer desenho (lição de 08/12) */
    if (est_ja_aberto(d, "ponte")) return 0;
    idioma_inicia("ponte");
    scr = DefaultScreen(d); W = DisplayWidth(d, scr); H = DisplayHeight(d, scr);
    win = XCreateSimpleWindow(d, RootWindow(d, scr), 0, 0, W, H, 0, 0, BlackPixel(d, scr));
    est_janela_app(d, win, _("Ponte"), "ponte");
    XSelectInput(d, win, ExposureMask | ButtonPressMask | ButtonReleaseMask | Button1MotionMask | StructureNotifyMask | KeyPressMask);
    XMapRaised(d, win); est_mt_liga(d, win, desenha);
    sup = cairo_xlib_surface_create(d, win, DefaultVisual(d, scr), W, H); cr = cairo_create(sup);
    carrega();
    if (getenv("EST_CHAVE_ESTADO")) { memset(&ed, 0, sizeof ed); ed_idx = -1; editando = 1; }   /* teste da chave (chave-teste) */
    int alvo = -1, px = 0, py = 0, rol0 = 0, arrastou = 0, apertado = 0; XEvent e;
    for (;;) {
        XNextEvent(d, &e);
        if (est_pediu_fechar(&e)) break;
        if (e.type == Expose && e.xexpose.count == 0) desenha();
        else if (e.type == ConfigureNotify && (e.xconfigure.width != W || e.xconfigure.height != H)) {
            W = e.xconfigure.width; H = e.xconfigure.height; cairo_xlib_surface_set_size(sup, W, H); desenha();
        } else if (e.type == KeyPress) {
            char b[16] = ""; KeySym k; int n = est_lookup(&e.xkey, b, sizeof b - 1, &k);
            if (k == XK_Escape) { if (editando && foco >= 0) foca(-1); else if (editando) { editando = 0; } else break; }
            else if (editando && foco >= 0) {
                char *v = ed.v[foco]; size_t l = strlen(v);
                if (est_tecla_colar(&e.xkey)) est_mt_cola(d, win, v, sizeof ed.v[0]);
                else if (k == XK_BackSpace && est_mt_substitui(v)) { }
                else if (k == XK_BackSpace) { while (l && (v[l - 1] & 0xC0) == 0x80) v[--l] = 0; if (l) v[--l] = 0; }
                else if (k == XK_Return || k == XK_KP_Enter || k == XK_Tab) foca(foco < NCAMPOS - 1 ? foco + 1 : -1);
                else if (n > 0 && (unsigned char)b[0] >= 32 && l + n < sizeof ed.v[0] - 1) { if (est_mt_substitui(v)) l = strlen(v); memcpy(v + l, b, n); v[l + n] = 0; }
            }
            desenha();
        } else if (e.type == ButtonPress && e.xbutton.button == 3) {   /* segurar o dedo num campo */
            int z = zona_em(e.xbutton.x, e.xbutton.y);
            if (editando && !est_mt.aberto && z >= 100 && z < 100 + NCAMPOS) {
                if (foco != z - 100) { foca(z - 100); desenha(); }
                est_mt_abre(e.xbutton.x, e.xbutton.y, foco == SENHA); desenha(); alvo = -2; apertado = 0;
            }
        } else if (e.type == ButtonPress && (e.xbutton.button == 4 || e.xbutton.button == 5)) {
            rolagem += e.xbutton.button == 4 ? -60 : 60; if (rolagem < 0) rolagem = 0; if (rolagem > rol_max) rolagem = rol_max; desenha();
        } else if (e.type == ButtonPress && e.xbutton.button == 1) {
            if (est_mt_aperta(e.xbutton.x, e.xbutton.y)) { alvo = -2; continue; }   /* arrastou uma alça da seleção */
            px = e.xbutton.x; py = e.xbutton.y; rol0 = rolagem; arrastou = 0; apertado = 1; alvo = zona_em(px, py);
            est_realca(cr, sup, px, py); XFlush(d);
        } else if (e.type == MotionNotify && apertado && !editando) {
            while (XCheckTypedWindowEvent(d, win, MotionNotify, &e)) ;
            int dy = e.xmotion.y - py; if (abs(dy) > 12 && py < H - 64) arrastou = 1;
            if (arrastou) { rolagem = rol0 - dy; if (rolagem < 0) rolagem = 0; if (rolagem > rol_max) rolagem = rol_max; desenha(); }
        } else if (e.type == ButtonRelease && e.xbutton.button == 1) {
            if (alvo == -2) { alvo = -1; continue; }
            apertado = 0;
            if (!arrastou) { int z = zona_em(e.xbutton.x, e.xbutton.y); if (z == alvo || (est_mt.aberto && z != alvo)) toque(z); }
            desenha();
        }
    }
    memset(sv, 0, sizeof sv); memset(&ed, 0, sizeof ed);
    if (editando && foco >= 0) est_executa("teclado esconder");
    return 0;
}
