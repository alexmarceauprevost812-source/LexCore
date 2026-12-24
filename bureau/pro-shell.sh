# LexOS - ce que le shell de LexOS Pro Terminal lit en partant (/etc/lexos/pro-shell)

# La premiere fois dans un volet : la banniere, a la place du mot de bienvenue de BusyBox
[ "$LEXOS_BANNIERE" ] && { unset LEXOS_BANNIERE; printf '\033[H\033[2J\033[3J'; lexos-pro-terminal --banniere; }

# Avant l'invite : ce qui s'est mal passe (Ctrl+C n'est pas une erreur)
lexos_fin() {
    case $1 in
        0|130) ;;
        127) printf '\033[31m✗ commande inconnue — tape « aide »\n\033[0m' ;;
        *)   printf '\033[31m✗ erreur (code %d)\n\033[0m' "$1" ;;
    esac
    return "$1"
}

# L'invite : ╭──(nom)─[dossier] puis ╰─(lexos)──➜ ; la fleche est rouge apres une erreur.
# La couleur 202 est celle du cadre : le terminal la change, meme pour ce qui est deja ecrit.
PS1='$(lexos_fin $?)\[\033]0;\w\007\033[0;38;5;202m\]╭──(\[\033[1;39m\]\u\[\033[0;38;5;202m\])─[\[\033[0;39m\]\w\[\033[0;38;5;202m\]]\[\033[0m\]\n\[\033[0;38;5;202m\]╰─(\[\033[1;38;5;202m\]lexos\[\033[0;38;5;202m\])──\[\033[1;38;5;$(($? ? 196 : 202))m\]➜\[\033[0m\] '

alias aide='lexos-pro-terminal --aide'
alias ll='ls -alh'
alias la='ls -A'
alias l='ls -CF'
alias ..='cd ..'
