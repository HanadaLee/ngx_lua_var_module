use strict;
use warnings;
use File::Path qw(make_path);
use File::Temp qw(tempdir);
use IPC::Open3;
use Symbol qw(gensym);
use Test::More;

my $nginx = $ENV{TEST_NGINX_BINARY} || 'nginx';
my $dir = tempdir(CLEANUP => 1);
make_path("$dir/logs");

sub check_config {
    my ($context, $directives, $expected) = @_;
    open my $conf, '>', "$dir/nginx.conf" or die $!;
    print {$conf} "events {}\n$context { $directives }\n";
    close $conf or die $!;

    my $err = gensym;
    my $pid = open3(undef, my $out, $err, $nginx, '-t', '-q', '-p', "$dir/",
                    '-c', 'nginx.conf');
    my $message = do { local $/; <$err> } // '';
    waitpid $pid, 0;
    if ($expected) {
        isnt($?, 0, "$context rejects $directives");
        like($message, $expected, 'reports the configuration error');
    } else {
        is($?, 0, "$context accepts $directives") or diag $message;
    }
}

for my $context (qw(http stream)) {
    check_config($context, 'lua_var $test_value; lua_var $test_headers_;', undef);
    check_config($context, 'lua_var $value; lua_var $value;', qr/duplicate/);
    check_config($context, 'lua_var $parent_; lua_var $parent_child_;', qr/overlapping/);
    check_config($context, 'lua_var $9invalid;', qr/invalid variable name/);
}
check_config('stream', 'lua_add_variable $native; lua_var $custom;', undef);

done_testing();
