"""Compatibility entry point for the original Linux developer command."""
if __package__:
    from .build import main, translate
else:
    from build import main, translate

if __name__ == '__main__':
    main(legacy=True)
