# The lock of the shared build folders, sourced by tools/ci.sh, tools/fuzz.sh and tools/product.sh: other sessions work
# in this checkout at the same time, and two runs in one build/cmake (two ninjas over one .ninja_deps), one run's
# `rm -rf` of the other's job folders, the network checks' fixed UDP ports or dist/product written by two would fail
# each other with errors that look like regressions.
#   . tools/build_lock.sh; kp_build_lock <the script's name>
# The lock is a flock(2) of koprulu-build.lock in the checkout's git folder (a worktree's own, so each checkout with its
# build/ has one; outside git, build/.lock), out of build/ so that a `rm -rf build` does not let a second run in. A
# small perl process takes it (macOS has no flock(1)) and holds it while the script's shell lives, polling its pid each
# second (a run that follows waits up to a second more): the shell keeps no descriptor of the lock, so nothing the
# script starts holds it after the script ends (a daemon such as adb's server, a background run of a failed check).
# Another run waits for it, saying whose it is. A script run by one that holds it (ci.sh's product.sh and fuzz.sh)
# finds KOPRULU_BUILD_LOCK_HELD naming a live pid and takes it only in name.
kp_build_lock() {
  local who="$1" dir state=""
  if [ -n "${KOPRULU_BUILD_LOCK_HELD:-}" ] && kill -0 "$KOPRULU_BUILD_LOCK_HELD" 2>/dev/null; then return 0; fi
  dir="$(git rev-parse --git-dir 2>/dev/null || true)"
  if [ -z "$dir" ] || [ ! -d "$dir" ]; then
    mkdir -p build
    dir=build
  fi
  # The perl process forks and its parent leaves at once: the holder is no child of the shell, so no `wait` of the
  # script waits for it (a process substitution would be bash 5's $!), and it prints "locked" once it holds the lock.
  # shellcheck disable=SC2016 # the perl program's own variables
  state="$(perl -MFcntl=:flock -e '
    my ($dir, $shell, $who) = @ARGV;
    my $pid = fork() // die "fork: $!\n";
    exit 0 if $pid;
    my $path = "$dir/koprulu-build.lock";
    sub said { my $f = shift; open(my $h, "<", $f) or return "unknown"; my $s = <$h> // "unknown"; chomp $s; $s }
    $SIG{INT} = $SIG{HUP} = "IGNORE"; # the shell ending ends the hold, not its terminal
    open(my $f, ">>", $path) or die "$path: $!\n";
    if (!flock($f, LOCK_EX | LOCK_NB)) {
      die "$path: $!\n" unless $!{EWOULDBLOCK};
      print STDERR "$who: waiting for another run\x27s lock of build/ (pid ", said("$path.pid"), ": ",
        said("$path.who"), ")\n";
      flock($f, LOCK_EX) or die "$path: $!\n";
    }
    for (["pid", $shell], ["who", $who]) {
      open(my $h, ">", "$path.$_->[0]") or die "$path.$_->[0]: $!\n";
      print $h "$_->[1]\n";
      close($h);
    }
    $| = 1;
    print "locked\n";
    close(STDOUT);
    open(STDIN, "<", "/dev/null");
    open(STDERR, ">", "/dev/null"); # no pipe of the caller held past the shell
    sleep 1 while kill(0, $shell);
  ' "$dir" "$$" "$who")" || true
  if [ "$state" != locked ]; then
    echo "$who: could not take the lock of build/ in $dir" >&2
    exit 1
  fi
  export KOPRULU_BUILD_LOCK_HELD="$$"
}
