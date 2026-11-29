# Moshi sandbox banner: once per login shell, on a terminal.
if [ -t 1 ] && [ -z "$MOSHI_SANDBOX_BANNER" ]; then
	export MOSHI_SANDBOX_BANNER=1
	printf '\n  \033[1mA real Linux kernel, running on your phone.\033[0m\n'
	printf '  \033[2mIt has the internet, and what you save stays. Try:\033[0m\n\n'
	printf '    \033[36mhtop\033[0m           live processes (q quits)\n'
	printf '    \033[36mtmux\033[0m           then Ctrl-b %%: split panes\n'
	printf '    \033[36mapk add git\033[0m    install packages\n'
	printf '    \033[36mmoshi-tour\033[0m     colors, Unicode and more\n\n'
fi
